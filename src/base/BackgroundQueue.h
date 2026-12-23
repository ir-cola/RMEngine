#pragma once
// 後ろで走らせる作業の列 (標準ライブラリだけ: ゲームにも入る)。Post した作業は作業スレッドで走り、呼んだスレッドは
// 待たない (WorkQueue の ParallelFor は終わるまで待つ: こちらは 1 コマに収まらない重い作業を、何コマかかけて作る物)。
// 作業は「急ぎ」の小さい順に始める (同じ急ぎは Post した順)。結果の受け取りは作業の側で (共有の物に書き、終わったら
// 印を立てる): この列は順番と待ち合わせだけを持つ。
//
//   BackgroundQueue jobs(2);
//   auto job = std::make_shared<Job>(...);
//   jobs.Post(distance, [job] { job->result = Make(job->input); job->done = true; });
//   ... 後のコマで: if (job->done) Use(job->result);
//
// 壊すとき: まだ始めていない作業は捨て、走っている作業は終わるまで待つ。
// 使うもの: 地形の草木の生やす場所 (区画ごと。game_x_terrain/runtime/TerrainDraw.cpp)。tests/TestBackgroundQueue.cpp でテストする。

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace rm {

class BackgroundQueue {
public:
    // `threads`: 作業スレッドの数 (1 以上。0 は 1)。
    explicit BackgroundQueue(unsigned threads = 1);
    ~BackgroundQueue();
    BackgroundQueue(const BackgroundQueue&) = delete;
    BackgroundQueue& operator=(const BackgroundQueue&) = delete;

    // `work` を作業スレッドで走らせる。`urgency` の小さい物から始める。
    void Post(float urgency, std::function<void()> work);
    // まだ始めていない作業の数。
    size_t Waiting() const;
    unsigned Threads() const { return static_cast<unsigned>(workers_.size()); }

private:
    struct Item {
        float urgency = 0;
        uint64_t order = 0;
        std::function<void()> work;
    };
    void Work(std::stop_token stop);

    mutable std::mutex mutex_;
    std::condition_variable_any wake_;
    std::vector<Item> items_;  // (始める順に並べない: 取るときに一番急ぐ物を探す。数は多くて数百)
    uint64_t posted_ = 0;
    std::vector<std::jthread> workers_;
};

}  // namespace rm
