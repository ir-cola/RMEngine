#pragma once
// 毎フレーム同じ物を作り直さないための覚え書き (2026-12-03: Painter の文字のレイアウトと幅)。
// 使った物はフレームの番号を付けて覚え、しばらく使われなかった物を捨てる。純粋
// (テストは tests/TestFrameCache.cpp)。
//
//   if (Value* v = cache.Find(key)) ...; else cache.Put(key, MakeValue());
//   cache.NextFrame();   // フレームの始めに 1 回
//
// 窓の大きさを変えている間などは、1 度しか使わない物が毎フレームたくさんできる。数が softLimit を超えたら、
// 前のフレームで使わなかった物を全部捨てる (際限なく増えない)。

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <utility>

namespace rm::ui {

template <class Key, class Value, class Hash = std::hash<Key>>
class FrameCache {
public:
    explicit FrameCache(uint32_t keepFrames = 120, size_t softLimit = 4096) : keep_(keepFrames), softLimit_(softLimit) {}

    // あれば使ったことにして返す (無ければ null)。
    Value* Find(const Key& key) {
        const auto it = map_.find(key);
        if (it == map_.end()) return nullptr;
        it->second.used = frame_;
        return std::addressof(it->second.value);  // (& ではなく: WRL の ComPtr は & で中身を手放す)
    }
    Value& Put(Key key, Value value) { return map_.insert_or_assign(std::move(key), Entry{std::move(value), frame_}).first->second.value; }

    // 次のフレームへ。keepFrames のあいだ使われなかった物を捨てる (64 フレームに 1 回見る)。
    void NextFrame() {
        ++frame_;
        if (map_.size() > softLimit_) {
            Sweep(2);  // (今終わったフレームで使った物は残す)
        } else if (frame_ % 64 == 0) {
            Sweep(keep_);
        }
    }
    void Clear() { map_.clear(); }
    size_t Size() const { return map_.size(); }

private:
    struct Entry {
        Value value;
        uint64_t used = 0;
    };
    // 最後に使ったのが `age` フレームより前の物を捨てる。
    void Sweep(uint64_t age) {
        for (auto it = map_.begin(); it != map_.end();) {
            it = frame_ - it->second.used >= age ? map_.erase(it) : std::next(it);
        }
    }
    std::unordered_map<Key, Entry, Hash> map_;
    uint64_t frame_ = 0;
    uint32_t keep_;
    size_t softLimit_;
};

}  // namespace rm::ui
