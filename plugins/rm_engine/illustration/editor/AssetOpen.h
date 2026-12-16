#pragma once
// アセットから絵を開くときの判断 (アセットのパネルのダブルクリックと、キャンバスへのドラッグ & ドロップの 1 本の道。
// docs/PAINT.md 5 章)。純粋: テストは tests/TestIllustPicture.cpp。

#include <cstdint>
#include <filesystem>
#include <string>

namespace rm::illustration {

// 拡張子を小文字で (".RMILLUST" → ".rmillust")。
std::string LowerExtension(const std::filesystem::path& file);

// アセットを開く (ダブルクリック・キャンバスに落とした) ときにすること。
enum class OpenAction : uint8_t {
    Ignore,       // 受け付けない (絵でも PNG でもない) か、もう開いている絵
    OpenPicture,  // .rmillust: その絵に切り替える (保存していない変更があれば先に聞く)
    AskPng,       // .png: 「新しい絵にする / 今の絵のレイヤーにする」を聞く
};
// sameAsOpen: 今開いている絵のファイル (落としても何もしない)。
OpenAction DecideOpen(const std::filesystem::path& file, bool sameAsOpen);

// 今の絵から離れる (別の絵を開く・新しい絵を作る) 前に、保存していない変更を聞くか。
bool NeedsLeaveConfirm(bool hasPicture, bool unsaved);

}  // namespace rm::illustration
