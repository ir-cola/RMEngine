// 後ろで走らせる作業の列 (src/base/BackgroundQueue) のテスト: どの作業も 1 回ずつ走る・急ぐ物から始める・
// Post した側は待たない・壊すとき始めていない作業は捨て、走っている作業は待つ。

#include "Test.h"

#include "base/BackgroundQueue.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using namespace rm;

namespace {
// `done` が `want` になるまで待つ (長くて 10 秒)。
bool WaitFor(const std::atomic<int>& done, int want) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (done.load() < want && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return done.load() == want;
}
}  // namespace

RM_TEST(BackgroundQueue_EveryWorkOnce) {
    for (const unsigned threads : {0u, 1u, 3u}) {
        BackgroundQueue q(threads);
        CHECK(q.Threads() == std::max(threads, 1u));
        std::vector<std::atomic<int>> hits(200);
        std::atomic<int> done{0};
        for (size_t i = 0; i < hits.size(); ++i) q.Post(static_cast<float>(i % 7), [&, i] {
                hits[i].fetch_add(1);
                done.fetch_add(1);
            });
        CHECK(WaitFor(done, 200));
        bool once = true;
        for (auto& h : hits) once = once && h.load() == 1;
        CHECK(once);
        CHECK(q.Waiting() == 0);
    }
}

RM_TEST(BackgroundQueue_UrgentFirstAndDoesNotBlock) {
    BackgroundQueue q(1);
    // 1 つ目の作業で作業スレッドを止めておき、その間に急ぎの違う作業を入れる (Post はすぐ戻る)。
    std::atomic<bool> release{false};
    std::atomic<int> done{0};
    std::mutex m;
    std::vector<int> order;
    q.Post(0, [&] {
        while (!release.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        done.fetch_add(1);
    });
    const auto before = std::chrono::steady_clock::now();
    for (const int u : {5, 1, 3, 1, 0}) q.Post(static_cast<float>(u), [&, u] {
            std::lock_guard lock(m);
            order.push_back(u);
            done.fetch_add(1);
        });
    CHECK(std::chrono::steady_clock::now() - before < std::chrono::seconds(1));  // (待たない)
    while (q.Waiting() != 5) std::this_thread::sleep_for(std::chrono::milliseconds(1));  // (1 つ目は走っている)
    release = true;
    CHECK(WaitFor(done, 6));
    CHECK(order == std::vector<int>({0, 1, 1, 3, 5}));
}

RM_TEST(BackgroundQueue_StopDropsWaitingAndWaitsRunning) {
    std::atomic<int> ran{0};
    std::atomic<bool> started{false}, finished{false};
    {
        BackgroundQueue q(1);
        q.Post(0, [&] {
            started = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            finished = true;
        });
        for (int i = 0; i < 10; ++i) q.Post(1, [&] { ran.fetch_add(1); });
        while (!started.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }  // (壊す: 走っている 1 つ目は終わるまで待ち、残りは捨てる)
    CHECK(finished.load());
    CHECK(ran.load() == 0);
}
