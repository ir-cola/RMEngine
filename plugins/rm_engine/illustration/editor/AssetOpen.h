#pragma once
// アセットから絵を開く・取り込むときの判断 (docs/PAINT.md 5 章)。純粋: テストは tests/TestIllustPicture.cpp。
//
//   キャンバス (アセットのダブルクリックも同じ)  絵 (.rmillust) → その絵に切り替える。画像 → 新しい絵にするか聞く
//   レイヤー (右の階層)                           画像 → 今の絵の、落とした行の間に新しいレイヤーとして入れる

#include <cstdint>
#include <filesystem>
#include <string>

namespace rm::illustration {

// 拡張子を小文字で (".RMILLUST" → ".rmillust")。
std::string LowerExtension(const std::filesystem::path& file);

// 読める画像か (WIC で読める形: .png .jpg .jpeg .bmp .gif .tif .tiff .ico)。大文字小文字は見ない。
bool IsReadableImage(const std::filesystem::path& file);

// 落とした所。アセットのダブルクリックはキャンバスと同じ。
enum class DropPlace : uint8_t { Canvas, Layers };

// 落とした (ダブルクリックした) ときにすること。
enum class OpenAction : uint8_t {
    Ignore,       // 受け付けない (枠・線を出さない)
    OpenPicture,  // .rmillust: その絵に切り替える (保存していない変更があれば先に聞く)
    AskImage,     // 画像: 「新しい絵にする / 今の絵のレイヤーにする」を聞く
    AddLayer,     // 画像: 今の絵の新しいレイヤーにする (落とした行の間に)
};
// sameAsOpen: 今開いている絵のファイル。hasPicture: 絵が開いている。
//   キャンバス: 絵 → 切り替える (同じ絵は Ignore)。画像 → AskImage。ほか → Ignore
//   レイヤー:   画像 → AddLayer (絵が開いていなければ Ignore)。絵・ほか → Ignore
OpenAction DecideDrop(const std::filesystem::path& file, DropPlace place, bool sameAsOpen, bool hasPicture);

// 今の絵から離れる (別の絵を開く・新しい絵を作る) 前に、保存していない変更を聞くか。
bool NeedsLeaveConfirm(bool hasPicture, bool unsaved);

// レイヤーの並びに入れる位置: 階層の表示の順 (上 = 手前が 0) の `displayIndex` の所に入れるとき、layers (下が 0) の何番目か。
size_t LayerInsertIndex(size_t displayIndex, size_t layerCount);

}  // namespace rm::illustration
