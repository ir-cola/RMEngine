#pragma once
// 動く GIF を、そのまま順に見せられる絵の並びにする (エディターのプレビュー)。
// GIF の 1 コマは「前の絵のどこを塗り替えるか」だけのことが多い: コマごとの置き場所と、次へ進む前の片付け方
// (disposal) のとおりに重ねて、どのコマも全体の絵にする (GifCanvas: 純粋。テスト: tests/TestImageFormats.cpp)。

#include "platform/Pixels.h"
#include "platform/Win.h"

#include <wincodec.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace rm::editor {

struct GifFrame {
    platform::Image image;
    double seconds = 0.1;  // 見せる長さ
};

// GIF の 1 コマの片付け方 (次のコマの前に)。
enum class GifDisposal : uint8_t { Keep, Clear, Restore };  // そのまま / そのコマの所を透明に / そのコマの前の絵に戻す

class GifCanvas {
public:
    GifCanvas(uint32_t width, uint32_t height);
    // コマ `part` (乗算済みの 32 ビット) を (left, top) に重ねた全体の絵を返し、次のコマのために片付ける。
    platform::Image Add(const platform::Image& part, uint32_t left, uint32_t top, GifDisposal disposal);

private:
    platform::Image canvas_;
};

// ファイルに書いてある待ち時間 (1/100 秒) → 秒。0 と 1 は、ブラウザーと同じく 0.1 秒にする。
double GifDelaySeconds(int hundredths);

// `bytes` の GIF の全部のコマ (PremultipliedBgra)。コマの絵の合計が `mostBytes` を超えたらそこまで (*cut)。
// 1 コマだけの GIF も読む。nullopt: *error に理由 (日本語)。
std::optional<std::vector<GifFrame>> DecodeGif(IWICImagingFactory* wic, std::span<const uint8_t> bytes, size_t mostBytes, bool* cut,
                                               std::string* error);

}  // namespace rm::editor
