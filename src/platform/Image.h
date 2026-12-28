#pragma once
// 画像 (PNG / JPEG / BMP / GIF / TIFF ... Windows が開けるもの全部) を、WIC (Windows Imaging
// Component - どの Windows にも入っている。自前のライブラリは無い) でピクセルにする。WIC が読めない TGA と
// PSD (Photoshop) は自前で読む (ImageFormats.h。使う側は同じ関数のまま)。
//
//   std::string error;
//   auto img = platform::DecodeImage(gfx.Wic(), bytes, platform::PixelOrder::Rgba, {4096, 4096}, &error);
//   // img->pixels: width * height * 4 バイト。行は上から
//
// Rgba は 3D のテクスチャ用 (ストレートアルファ。ファイルの言うとおり)。PremultipliedBgra は
// Direct2D が描く形 (BitmapFromImage)。`fit` より大きい画像は、形を保ったまま、その中に収まるよう
// 縮小する (0 = その方向に制限なし)。ゲームも使う (テクスチャ) ので、ゲームに入る。

#include "platform/Pixels.h"
#include "platform/Win.h"

#include <d2d1_1.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace rm::platform {


// nullopt: *error に理由 (日本語)。
std::optional<Image> DecodeImage(IWICImagingFactory* wic, std::span<const uint8_t> bytes, PixelOrder order, Fit fit,
                                 std::string* error);
std::optional<Image> LoadImageFile(IWICImagingFactory* wic, const std::filesystem::path& file, PixelOrder order, Fit fit,
                                   std::string* error);

// 16 ビットの灰色の画像 (高さの絵: 地形の取り込み・書き出し。docs/TERRAIN.md 段階 9)。行は上から。
struct Gray16 {
    uint32_t width = 0, height = 0;
    std::vector<uint16_t> pixels;
};
// 画像を 16 ビットの灰色に (8 ビットの絵・色の絵は明るさを 16 ビットに広げる)。nullopt: *error に理由 (日本語)。
std::optional<Gray16> DecodeGray16(IWICImagingFactory* wic, std::span<const uint8_t> bytes, std::string* error);
// 16 ビットの灰色の PNG のバイト列。nullopt: *error に理由 (日本語)。
std::optional<std::string> EncodeGray16Png(IWICImagingFactory* wic, const Gray16& image, std::string* error);
// 色の画像 (Rgba の並び: ストレートアルファ) の PNG のバイト列 (LDtk の IntGrid の色の絵。docs/TILEMAP.md 24 章)。nullopt: *error に理由 (日本語)。
std::optional<std::string> EncodeRgbaPng(IWICImagingFactory* wic, const Image& image, std::string* error);

// 画像のピクセルでの大きさ。ヘッダーだけを読む (デコードしない)。WIC が読めないものなら nullopt。
std::optional<std::pair<uint32_t, uint32_t>> ImageFileSize(IWICImagingFactory* wic, const std::filesystem::path& file);

// 呼んだスレッド用の WIC ファクトリー (初回に作り、そのために COM を始める): ワーカー
// スレッドがデコードに使うもの (UI のファクトリー Gfx::Wic は UI スレッドに残る)。作れないときは null。
IWICImagingFactory* ThreadImagingFactory();

// PremultipliedBgra の画像の Direct2D ビットマップ (作れないときは null)。
Microsoft::WRL::ComPtr<ID2D1Bitmap> BitmapFromImage(ID2D1DeviceContext* dc, const Image& image);

// Direct2D のエフェクト (色を掛けるなど) に入れたビットマップは、自分の DPI ではなく、描く先 (コンテキスト) の
// DPI で読まれる。ビットマップの DIP の長さにこれを掛けると、エフェクトの出力 (DrawImage の座標) での長さになる
// (同じ DPI なら 1)。掛けないと、画面の拡大率が 100% でない PC で、色を掛けた絵だけが小さく左上に寄った
// (2026-12-11: 押したボタンの「乗ったときの画像」)。
float EffectInputScale(float bitmapDpi, float contextDpi);
float EffectInputScale(ID2D1DeviceContext* dc, ID2D1Bitmap* bitmap);

}  // namespace rm::platform
