// 毎フレーム作り直さないための覚え書き (src/ui/FrameCache.h) のテスト: 使っている物は残り、
// しばらく使われなかった物は捨てられる、数が多すぎると前のフレームで使わなかった物を捨てる。

#include "Test.h"

#include "ui/FrameCache.h"

#include <string>

using rm::ui::FrameCache;

RM_TEST(FrameCache_FindsWhatWasPut) {
    FrameCache<std::wstring, int> cache;
    CHECK(cache.Find(L"あ") == nullptr);
    cache.Put(L"あ", 1);
    CHECK(cache.Find(L"あ") && *cache.Find(L"あ") == 1);
    cache.Put(L"あ", 2);  // (置き換える)
    CHECK(*cache.Find(L"あ") == 2);
    CHECK(cache.Size() == 1);
}

RM_TEST(FrameCache_KeepsUsedDropsUnused) {
    FrameCache<int, int> cache(10, 1000);
    cache.Put(1, 10);
    cache.Put(2, 20);
    for (int f = 0; f < 200; ++f) {
        CHECK(cache.Find(1) != nullptr);  // 1 は毎フレーム使う
        cache.NextFrame();
    }
    CHECK(cache.Find(1) != nullptr);
    CHECK(cache.Find(2) == nullptr);  // 2 は使われなかった: 捨てた
}

RM_TEST(FrameCache_NotDroppedTooSoon) {
    FrameCache<int, int> cache(120, 1000);
    cache.Put(1, 10);
    for (int f = 0; f < 100; ++f) cache.NextFrame();
    CHECK(cache.Find(1) != nullptr);  // (まだ 120 フレームたっていない)
}

RM_TEST(FrameCache_TooManyDropsLastFrames) {
    FrameCache<int, int> cache(120, 8);
    for (int i = 0; i < 20; ++i) cache.Put(i, i);  // 1 度しか使わない物がたくさん
    cache.NextFrame();
    cache.Put(100, 1);
    CHECK(cache.Find(100) != nullptr);
    cache.NextFrame();  // (21 個 > 8: 前のフレームで使わなかった物を捨てる)
    CHECK(cache.Size() == 1);
    CHECK(cache.Find(100) != nullptr);
}

namespace {
// & を上書きした型 (WRL の ComPtr は & で中身を手放す)。覚え書きはそれを使わずに場所を返す。
struct Grabby {
    int value = 0;
    Grabby* operator&() {
        value = -1;
        return nullptr;
    }
};
}  // namespace

RM_TEST(FrameCache_ValueWithOverloadedAddressOf) {
    FrameCache<int, Grabby> cache;
    cache.Put(1, Grabby{7});
    Grabby* found = cache.Find(1);
    CHECK(found != nullptr);
    CHECK(found && found->value == 7);
}
