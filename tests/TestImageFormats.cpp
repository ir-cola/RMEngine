// WIC が読めない画像の形式 (src/platform/ImageFormats: TGA・PSD) と、動く GIF (src/editor/assets/Gif) のテスト。
// ファイルのバイト列はここで組み立てる (見本のファイルは要らない)。

#include "Test.h"

#include "base/Utf.h"
#include "editor/assets/Gif.h"
#include "platform/Image.h"
#include "platform/ImageFormats.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>

using namespace rm;
using namespace rm::platform;

namespace {

using Bytes = std::vector<uint8_t>;

void Add(Bytes& b, std::initializer_list<int> v) {
    for (const int x : v) b.push_back(static_cast<uint8_t>(x));
}
void Be(Bytes& b, uint32_t v, int size) {
    for (int i = size - 1; i >= 0; --i) b.push_back(static_cast<uint8_t>(v >> (i * 8)));
}

Bytes Tga(int type, int w, int h, int bits, int descriptor) {
    Bytes b;
    Add(b, {0, type == 1 || type == 9 ? 1 : 0, type, 0, 0, 0, 0, 0, 0, 0, 0, 0, w & 255, w >> 8, h & 255, h >> 8, bits, descriptor});
    return b;
}

bool PixelIs(const Image& img, size_t index, int r, int g, int b, int a) {
    const uint8_t* p = &img.pixels[index * 4];
    return p[0] == r && p[1] == g && p[2] == b && p[3] == a;
}

// PSD の頭 (色の表・リソース・レイヤーの所まで)。layers: レイヤーの数 (マイナス = 1 つ目の余分なチャンネルが透明さ)。
// composite: -1 = 版の情報なし、0 / 1 = 重ねた絵が無い / ある。
Bytes Psd(int channels, uint32_t w, uint32_t h, int depth, int mode, int layers, int composite, const Bytes& colors = {}) {
    Bytes b;
    Add(b, {'8', 'B', 'P', 'S', 0, 1, 0, 0, 0, 0, 0, 0});
    Be(b, static_cast<uint32_t>(channels), 2);
    Be(b, h, 4);
    Be(b, w, 4);
    Be(b, static_cast<uint32_t>(depth), 2);
    Be(b, static_cast<uint32_t>(mode), 2);
    Be(b, static_cast<uint32_t>(colors.size()), 4);
    b.insert(b.end(), colors.begin(), colors.end());
    Bytes res;
    if (composite >= 0) {
        // (前に別のリソース。名前と中身の長さが奇数: そろえる 1 バイトを読み飛ばせる)
        Add(res, {'8', 'B', 'I', 'M', 3, 0xED, 2, 'a', 'b', 0});
        Be(res, 3, 4);
        Add(res, {1, 2, 3, 0});
        Add(res, {'8', 'B', 'I', 'M', 4, 0x21, 0, 0});
        Be(res, 6, 4);
        Add(res, {0, 0, 0, 1, composite, 0});
    }
    Be(b, static_cast<uint32_t>(res.size()), 4);
    b.insert(b.end(), res.begin(), res.end());
    if (layers == 0) {
        Be(b, 0, 4);
    } else {
        Be(b, 6, 4);  // レイヤーの所
        Be(b, 2, 4);  // レイヤーの情報
        Be(b, static_cast<uint16_t>(static_cast<int16_t>(layers)), 2);
    }
    return b;
}

}  // namespace

RM_TEST(Tga_ColorsAndOrder) {
    std::string err;
    // 24 ビット、下から (ふつうの TGA): 下の行 = 赤・緑、上の行 = 青・白。
    Bytes b = Tga(2, 2, 2, 24, 0);
    Add(b, {0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255});
    CHECK(LooksLikeTga(b));
    auto img = DecodeTga(b, &err);
    CHECK(img && img->width == 2 && img->height == 2);
    if (img) {
        CHECK(PixelIs(*img, 0, 0, 0, 255, 255) && PixelIs(*img, 1, 255, 255, 255, 255));
        CHECK(PixelIs(*img, 2, 255, 0, 0, 255) && PixelIs(*img, 3, 0, 255, 0, 255));
    }
    // 上から・右から。
    b[17] = 0x30;
    img = DecodeTga(b, &err);
    CHECK(img && PixelIs(*img, 1, 255, 0, 0, 255) && PixelIs(*img, 0, 0, 255, 0, 255) && PixelIs(*img, 3, 0, 0, 255, 255));
    // 32 ビット: アルファ。全部 0 なら「使っていない」= 不透明。
    b = Tga(2, 2, 1, 32, 0x28);
    Add(b, {1, 2, 3, 128, 4, 5, 6, 0});
    img = DecodeTga(b, &err);
    CHECK(img && PixelIs(*img, 0, 3, 2, 1, 128) && PixelIs(*img, 1, 6, 5, 4, 0));
    b[18 + 3] = 0;
    img = DecodeTga(b, &err);
    CHECK(img && PixelIs(*img, 0, 3, 2, 1, 255) && PixelIs(*img, 1, 6, 5, 4, 255));
    // 16 ビット (5 5 5): 赤だけ・白。
    b = Tga(2, 2, 1, 16, 0x20);
    Add(b, {0x00, 0x7C, 0xFF, 0x7F});
    img = DecodeTga(b, &err);
    CHECK(img && PixelIs(*img, 0, 255, 0, 0, 255) && PixelIs(*img, 1, 255, 255, 255, 255));
}

RM_TEST(Tga_RleGrayAndMap) {
    std::string err;
    // RLE: 同じ色 3 つ + そのまま 1 つ。頭の後ろの ID (2 バイト) は飛ばす。
    Bytes b = Tga(10, 4, 1, 24, 0x20);
    b[0] = 2;
    Add(b, {'i', 'd', 0x82, 0, 0, 255, 0x00, 255, 0, 0});
    auto img = DecodeTga(b, &err);
    CHECK(img && PixelIs(*img, 0, 255, 0, 0, 255) && PixelIs(*img, 2, 255, 0, 0, 255) && PixelIs(*img, 3, 0, 0, 255, 255));
    // 灰色。
    b = Tga(3, 2, 1, 8, 0x20);
    Add(b, {10, 200});
    img = DecodeTga(b, &err);
    CHECK(img && PixelIs(*img, 0, 10, 10, 10, 255) && PixelIs(*img, 1, 200, 200, 200, 255));
    // 色の表 (2 色): 表に無い番号でも落ちない。
    b = Tga(1, 3, 1, 8, 0x20);
    b[5] = 2;
    b[7] = 24;
    Add(b, {0, 0, 255, 0, 255, 0, 1, 0, 9});
    img = DecodeTga(b, &err);
    CHECK(img && PixelIs(*img, 0, 0, 255, 0, 255) && PixelIs(*img, 1, 255, 0, 0, 255) && PixelIs(*img, 2, 0, 0, 0, 255));
}

RM_TEST(Tga_Broken) {
    std::string err;
    Bytes b = Tga(2, 100, 100, 24, 0);
    Add(b, {1, 2, 3});
    CHECK(!DecodeTga(b, &err) && !err.empty());
    b = Tga(10, 100, 100, 24, 0);
    Add(b, {0xFF, 1, 2});
    CHECK(!DecodeTga(b, &err));
    CHECK(!LooksLikeTga(Bytes{1, 2, 3}));
    CHECK(!LooksLikeTga(Tga(7, 4, 4, 24, 0)));   // 無い種類
    CHECK(!LooksLikeTga(Tga(2, 0, 4, 24, 0)));   // 幅 0
    CHECK(!LooksLikeTga(Tga(2, 4, 4, 12, 0)));   // 無い深さ
    // 途中で切れたどの長さでも落ちない。
    b = Tga(9, 3, 3, 8, 0);
    b[5] = 4;
    b[7] = 32;
    Add(b, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 0x84, 1, 0x03, 0, 1, 2, 3});
    CHECK(DecodeTga(b, &err).has_value());
    for (size_t n = 0; n < b.size(); ++n) CHECK(!DecodeTga(std::span(b).first(n), &err));
}

RM_TEST(Psd_ColorsAndPacking) {
    std::string err;
    // RGB 8 ビット、圧縮なし。
    Bytes b = Psd(3, 2, 1, 8, 3, 0, 1);
    Add(b, {0, 0, 10, 20, 30, 40, 50, 60});
    CHECK(IsPsd(b));
    auto img = DecodePsd(b, &err);
    CHECK(img && img->width == 2 && img->height == 1 && PixelIs(*img, 0, 10, 30, 50, 255) && PixelIs(*img, 1, 20, 40, 60, 255));
    // RLE: 4 つ同じ / そのまま 4 つ。
    b = Psd(3, 4, 1, 8, 3, 0, -1);
    Add(b, {0, 1, 0, 2, 0, 5, 0, 2, 0xFD, 7, 3, 1, 2, 3, 4, 0xFD, 9});
    img = DecodePsd(b, &err);
    CHECK(img && PixelIs(*img, 0, 7, 1, 9, 255) && PixelIs(*img, 3, 7, 4, 9, 255));
    // 16 ビットの灰色。
    b = Psd(1, 2, 1, 16, 1, 0, -1);
    Add(b, {0, 0, 0xFF, 0xFF, 0x80, 0x80});
    img = DecodePsd(b, &err);
    CHECK(img && PixelIs(*img, 0, 255, 255, 255, 255) && PixelIs(*img, 1, 128, 128, 128, 255));
    // 32 ビット (リニア 1.0 と 0)。
    b = Psd(1, 2, 1, 32, 1, 0, -1);
    Add(b, {0, 0, 0x3F, 0x80, 0, 0, 0, 0, 0, 0});
    img = DecodePsd(b, &err);
    CHECK(img && PixelIs(*img, 0, 255, 255, 255, 255) && PixelIs(*img, 1, 0, 0, 0, 255));
    // CMYK: インク無し = 白・墨 100% = 黒。
    b = Psd(4, 2, 1, 8, 4, 0, -1);
    Add(b, {0, 0, 255, 255, 255, 255, 255, 255, 255, 0});
    img = DecodePsd(b, &err);
    CHECK(img && PixelIs(*img, 0, 255, 255, 255, 255) && PixelIs(*img, 1, 0, 0, 0, 255));
    // 色の表 (赤 256・緑 256・青 256 の順)。
    Bytes map(768, 0);
    map[5] = 11, map[256 + 5] = 22, map[512 + 5] = 33;
    b = Psd(1, 1, 1, 8, 2, 0, -1, map);
    Add(b, {0, 0, 5});
    img = DecodePsd(b, &err);
    CHECK(img && PixelIs(*img, 0, 11, 22, 33, 255));
    // 2 値: 1 が黒。
    b = Psd(1, 10, 1, 1, 0, 0, -1);
    Add(b, {0, 0, 0x80, 0x40});
    img = DecodePsd(b, &err);
    CHECK(img && PixelIs(*img, 0, 0, 0, 0, 255) && PixelIs(*img, 1, 255, 255, 255, 255) && PixelIs(*img, 9, 0, 0, 0, 255));
}

RM_TEST(Psd_Transparency) {
    std::string err;
    // 透明な絵: 重ねた絵は白の上の色で入っている。半分透けた赤 (255, 127, 127) → 元の赤に戻る。
    Bytes b = Psd(4, 1, 1, 8, 3, -1, 1);
    Add(b, {0, 0, 255, 127, 127, 128});
    auto img = DecodePsd(b, &err);
    CHECK(img && PixelIs(*img, 0, 255, 0, 0, 128));
    // レイヤーがあって透明でない絵の 4 つ目は、保存した選択範囲: 使わない。
    b = Psd(4, 1, 1, 8, 3, 1, 1);
    Add(b, {0, 0, 10, 20, 30, 0});
    img = DecodePsd(b, &err);
    CHECK(img && PixelIs(*img, 0, 10, 20, 30, 255));
    // レイヤーの無い絵の 4 つ目は、アルファチャンネル (色はそのまま)。
    b = Psd(4, 1, 1, 8, 3, 0, 1);
    Add(b, {0, 0, 10, 20, 30, 40});
    img = DecodePsd(b, &err);
    CHECK(img && PixelIs(*img, 0, 10, 20, 30, 40));
}

RM_TEST(Psd_WhyNotReadable) {
    std::string err;
    // 重ねた絵の無いファイル: どうすればよいかを言う。
    Bytes b = Psd(3, 1, 1, 8, 3, 1, 0);
    Add(b, {0, 0, 255, 255, 255});
    CHECK(!DecodePsd(b, &err) && err.find("互換性を優先") != std::string::npos);
    b = Psd(3, 1, 1, 8, 9, 0, 1);  // Lab
    Add(b, {0, 0, 1, 2, 3});
    CHECK(!DecodePsd(b, &err) && err.find("Lab") != std::string::npos);
    // 途中で切れたどの長さでも落ちない。
    b = Psd(3, 4, 1, 8, 3, 0, 1);
    Add(b, {0, 1, 0, 2, 0, 5, 0, 2, 0xFD, 7, 3, 1, 2, 3, 4, 0xFD, 9});
    CHECK(DecodePsd(b, &err).has_value());
    for (size_t n = 0; n < b.size(); ++n) CHECK(!DecodePsd(std::span(b).first(n), &err));
}

// ふつうの入口 (DecodeImage・ImageFileSize) が、どの形式でも同じに読む: テクスチャもサムネイルもここを通る。
RM_TEST(Image_ReadsTgaAndPsdLikePng) {
    IWICImagingFactory* wic = ThreadImagingFactory();
    CHECK(wic != nullptr);
    if (!wic) return;
    std::string err;
    Bytes tga = Tga(2, 2, 1, 32, 0x28);
    Add(tga, {0, 0, 200, 128, 10, 20, 30, 255});
    Bytes psd = Psd(3, 3, 1, 8, 3, 0, 1);
    Add(psd, {0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9});
    auto img = DecodeImage(wic, tga, PixelOrder::Rgba, {}, &err);
    CHECK(img && img->width == 2 && PixelIs(*img, 0, 200, 0, 0, 128) && PixelIs(*img, 1, 30, 20, 10, 255));
    img = DecodeImage(wic, tga, PixelOrder::PremultipliedBgra, {}, &err);
    CHECK(img && img->pixels[0] == 0 && img->pixels[2] >= 99 && img->pixels[2] <= 101 && img->pixels[3] == 128);
    img = DecodeImage(wic, psd, PixelOrder::Rgba, {}, &err);
    CHECK(img && img->width == 3 && PixelIs(*img, 1, 2, 5, 8, 255));
    img = DecodeImage(wic, tga, PixelOrder::Rgba, Fit{1, 0}, &err);  // 縮める
    CHECK(img && img->width == 1);
    const Bytes junk{1, 2, 3, 4, 5};
    err.clear();
    CHECK(!DecodeImage(wic, junk, PixelOrder::Rgba, {}, &err) && !err.empty());

    const auto dir = std::filesystem::temp_directory_path() / "rm_test_image_formats";
    std::filesystem::create_directories(dir);
    for (const auto& [name, bytes, width] : {std::tuple{"a.tga", &tga, 2u}, std::tuple{"b.psd", &psd, 3u}}) {
        const auto file = dir / name;
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
        const auto size = ImageFileSize(wic, file);
        CHECK(size && size->first == width && size->second == 1);
        CHECK(LoadImageFile(wic, file, PixelOrder::Rgba, {}, &err).has_value());
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

RM_TEST(Gif_FramesAreWholePictures) {
    // 2 x 1。1: 赤 赤 (0.2 秒)・2: 右だけ緑、見せた後その所を消す (待ち 0 = 0.1 秒)・3: 左だけ青 (0.05 秒)。
    static constexpr uint8_t kGif[] = {
        0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 2,    0,    1,    0,    0x91, 0,    0,    0,    0,    0,    0xff, 0,    0,    0,    0xff, 0,    0,   0,
        0xff, 0x21, 0xf9, 4,    4,    0x14, 0,    0,    0,    0x2c, 0,    0,    0,    0,    2,    0,    1,    0,    0,    2,    2,    0x0c, 0x53, 0,
        0x21, 0xf9, 4,    8,    0,    0,    0,    0,    0x2c, 1,    0,    0,    0,    1,    0,    1,    0,    0,    2,    2,    0x54, 1,    0,   0x21,
        0xf9, 4,    4,    5,    0,    0,    0,    0x2c, 0,    0,    0,    0,    1,    0,    1,    0,    0,    2,    2,    0x5c, 1,    0,    0x3b};
    std::string err;
    bool cut = true;
    const auto frames = editor::DecodeGif(ThreadImagingFactory(), kGif, 1 << 20, &cut, &err);
    CHECK(frames && frames->size() == 3 && !cut);
    if (!frames || frames->size() != 3) return;
    const auto is = [&](size_t frame, size_t pixel, int b, int g, int r, int a) {  // (乗算済みの B G R A)
        const uint8_t* p = &(*frames)[frame].image.pixels[pixel * 4];
        return p[0] == b && p[1] == g && p[2] == r && p[3] == a;
    };
    for (const auto& f : *frames) CHECK(f.image.width == 2 && f.image.height == 1);
    CHECK(is(0, 0, 0, 0, 255, 255) && is(0, 1, 0, 0, 255, 255));
    CHECK(is(1, 0, 0, 0, 255, 255) && is(1, 1, 0, 255, 0, 255));
    CHECK(is(2, 0, 255, 0, 0, 255) && is(2, 1, 0, 0, 0, 0));
    CHECK(std::abs((*frames)[0].seconds - 0.2) < 1e-6);
    CHECK(std::abs((*frames)[1].seconds - 0.1) < 1e-6);
    CHECK(std::abs((*frames)[2].seconds - 0.05) < 1e-6);
    // 上限: 2 コマ分 (8 バイトずつ)。
    const auto few = editor::DecodeGif(ThreadImagingFactory(), kGif, 16, &cut, &err);
    CHECK(few && few->size() == 2 && cut);
    CHECK(!editor::DecodeGif(ThreadImagingFactory(), std::span(kGif).first(5), 1 << 20, &cut, &err) && !err.empty());
}

RM_TEST(Gif_CanvasRestoresAndStaysInside) {
    using editor::GifDisposal;
    editor::GifCanvas canvas(2, 2);
    Image dot;
    dot.width = dot.height = 1;
    dot.pixels = {1, 2, 3, 255};
    Image shown = canvas.Add(dot, 0, 0, GifDisposal::Restore);
    CHECK(shown.pixels[0] == 1);
    dot.pixels = {9, 9, 9, 255};
    shown = canvas.Add(dot, 1, 1, GifDisposal::Keep);
    CHECK(shown.pixels[0] == 0 && shown.pixels[12] == 9);
    shown = canvas.Add(dot, 5, 5, GifDisposal::Clear);  // 外: 何もしない
    CHECK(shown.pixels[12] == 9);
    Image big;
    big.width = big.height = 3;
    big.pixels.assign(36, 7);
    big.pixels[3] = 0;  // 透明な所は前の絵のまま (色が入っていても)
    shown = canvas.Add(big, 1, 1, GifDisposal::Keep);
    CHECK(shown.pixels[12] == 9 && shown.pixels.size() == 16);
}
