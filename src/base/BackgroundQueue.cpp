#include "base/BackgroundQueue.h"

#include <algorithm>
#include <utility>

namespace rm {

BackgroundQueue::BackgroundQueue(unsigned threads) {
    threads = std::max(threads, 1u);
    for (unsigned i = 0; i < threads; ++i) workers_.emplace_back([this](std::stop_token stop) { Work(stop); });
}

BackgroundQueue::~BackgroundQueue() {
    {
        std::lock_guard lock(mutex_);
        items_.clear();  // (まだ始めていない作業は捨てる)
    }
    for (auto& w : workers_) w.request_stop();
    wake_.notify_all();
    workers_.clear();  // (jthread は止めて join する: 走っている作業は終わるまで待つ)
}

void BackgroundQueue::Post(float urgency, std::function<void()> work) {
    if (!work) return;
    {
        std::lock_guard lock(mutex_);
        items_.push_back({urgency, posted_++, std::move(work)});
    }
    wake_.notify_one();
}

size_t BackgroundQueue::Waiting() const {
    std::lock_guard lock(mutex_);
    return items_.size();
}

void BackgroundQueue::Work(std::stop_token stop) {
    while (true) {
        std::function<void()> work;
        {
            std::unique_lock lock(mutex_);
            if (!wake_.wait(lock, stop, [&] { return !items_.empty(); })) return;  // (止めるように言われた)
            const auto first = std::min_element(items_.begin(), items_.end(), [](const Item& a, const Item& b) {
                return a.urgency != b.urgency ? a.urgency < b.urgency : a.order < b.order;
            });
            work = std::move(first->work);
            items_.erase(first);
        }
        work();
    }
}

}  // namespace rm
