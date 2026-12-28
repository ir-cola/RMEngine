#include "platform/ImageFormats.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <vector>

namespace rm::platform {

namespace {

constexpr uint64_t kMaxPixels = 16384ull * 16384ull;  // (platform/Image.cpp と同じ: 大きすぎると言い張る壊れたファイル)
constexpr size_t kTgaHeader = 18;
constexpr size_t kPsdHeader = 26;

std::nullopt_t Fail(std::string* error, std::string why) {
    if (error) *error = std::move(why);
    return std::nullopt;
}

struct TgaHeader {
    uint8_t idLength = 0, mapType = 0, type = 0, mapEntryBits = 0, bits = 0, descriptor = 0;
    uint16_t mapFirst = 0, mapLength = 0, width = 0, height = 0;
    bool Rle() const { return type >= 9; }
    int Look() const { return type & 7; }  // 1: 色の表、2: 色、3: 灰色
};

std::optional<TgaHeader> ReadTgaHeader(std::span<const uint8_t> b) {
    if (b.size() < kTgaHeader) return std::nullopt;
    const auto u16 = [&](size_t at) { return static_cast<uint16_t>(b[at] | (b[at + 1] << 8)); };
    TgaHeader h;
    h.idLength = b[0];
    h.mapType = b[1];
    h.type = b[2];
    h.mapFirst = u16(3);
    h.mapLength = u16(5);
    h.mapEntryBits = b[7];
    h.width = u16(12);
    h.height = u16(14);
    h.bits = b[16];
    h.descriptor = b[17];
    const bool typeOk = h.type == 1 || h.type == 2 || h.type == 3 || h.type == 9 || h.type == 10 || h.type == 11;
    if (!typeOk || h.mapType > 1 || h.width == 0 || h.height == 0 || (h.descriptor & 0xC0) != 0) return std::nullopt;
    const auto colorBits = [](int n) { return n == 15 || n == 16 || n == 24 || n == 32; };
    switch (h.Look()) {
        case 1:
            if (h.mapType != 1 || h.mapLength == 0 || !colorBits(h.mapEntryBits) || (h.bits != 8 && h.bits != 16)) return std::nullopt;
            break;
        case 2:
            if (!colorBits(h.bits)) return std::nullopt;
            break;
        default:
            if (h.bits != 8 && h.bits != 16) return std::nullopt;
            break;
    }
    return h;
}

using Rgba = std::array<uint8_t, 4>;

// 1 色 (`bits`: 15 / 16 / 24 / 32。小さい桁から B G R A)。
Rgba TgaColor(const uint8_t* p, int bits, bool alphaBit) {
    if (bits >= 24) return {p[2], p[1], p[0], bits == 32 ? p[3] : uint8_t{255}};
    const int v = p[0] | (p[1] << 8);
    const auto five = [](int x) { return static_cast<uint8_t>((x * 255 + 15) / 31); };
    return {five((v >> 10) & 31), five((v >> 5) & 31), five(v & 31), static_cast<uint8_t>(!alphaBit || (v & 0x8000) ? 255 : 0)};
}

struct PsdHeader {
    bool big = false;  // PSB
    int channels = 0, depth = 0, mode = 0;
    uint32_t width = 0, height = 0;
};

uint16_t Be16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }
uint32_t Be32(const uint8_t* p) { return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3]; }

std::optional<PsdHeader> ReadPsdHeader(std::span<const uint8_t> b) {
    if (b.size() < kPsdHeader || !IsPsd(b)) return std::nullopt;
    const int version = Be16(&b[4]);
    if (version != 1 && version != 2) return std::nullopt;
    PsdHeader h;
    h.big = version == 2;
    h.channels = Be16(&b[12]);
    h.height = Be32(&b[14]);
    h.width = Be32(&b[18]);
    h.depth = Be16(&b[22]);
    h.mode = Be16(&b[24]);
    return h;
}

// 並びの中を前から読む (足りなければ ok が false のまま)。
struct Reader {
    std::span<const uint8_t> b;
    size_t at = 0;
    bool ok = true;
    bool Has(uint64_t n) {
        if (ok && n <= b.size() - at) return true;
        ok = false;
        return false;
    }
    uint16_t U16() {
        if (!Has(2)) return 0;
        at += 2;
        return Be16(&b[at - 2]);
    }
    uint32_t U32() {
        if (!Has(4)) return 0;
        at += 4;
        return Be32(&b[at - 4]);
    }
    uint64_t Length(bool eight) {
        const uint64_t high = eight ? U32() : 0;
        return (high << 32) | U32();
    }
    std::span<const uint8_t> Take(uint64_t n) {
        if (!Has(n)) return {};
        at += static_cast<size_t>(n);
        return b.subspan(at - static_cast<size_t>(n), static_cast<size_t>(n));
    }
};

// PackBits (PSD の RLE) の 1 行。
bool UnpackBits(std::span<const uint8_t> in, std::span<uint8_t> out) {
    size_t i = 0, o = 0;
    while (o < out.size()) {
        if (i >= in.size()) return false;
        const int n = static_cast<int8_t>(in[i++]);
        if (n >= 0) {
            const size_t count = static_cast<size_t>(n) + 1;
            if (count > in.size() - i || count > out.size() - o) return false;
            std::memcpy(&out[o], &in[i], count);
            i += count;
            o += count;
        } else if (n != -128) {
            const size_t count = static_cast<size_t>(1 - n);
            if (i >= in.size() || count > out.size() - o) return false;
            std::memset(&out[o], in[i++], count);
            o += count;
        }
    }
    return true;
}

// 絵のリソースの中の「版の情報」(1057): 重ねた絵が本物か。無ければ本物とみなす (古い Photoshop・ほかのソフト)。
bool HasRealComposite(std::span<const uint8_t> resources) {
    Reader r{resources};
    while (r.ok && r.at + 12 <= resources.size()) {
        const auto sign = r.Take(4);
        if (!r.ok || std::memcmp(sign.data(), "8BIM", 4) != 0) return true;
        const uint16_t id = r.U16();
        if (!r.Has(1)) return true;
        r.Take((size_t{resources[r.at]} + 2) & ~size_t{1});  // 名前 (長さ 1 バイト + 文字。偶数にそろえる)
        const uint32_t size = r.U32();
        const auto data = r.Take(size);
        if (!r.ok) return true;
        if (size & 1) r.Take(1);
        if (id == 1057) return data.size() < 5 || data[4] != 0;
    }
    return true;
}

}  // namespace

bool IsPsd(std::span<const uint8_t> b) { return b.size() >= 4 && std::memcmp(b.data(), "8BPS", 4) == 0; }

bool LooksLikeTga(std::span<const uint8_t> b) { return ReadTgaHeader(b).has_value(); }

std::optional<std::pair<uint32_t, uint32_t>> OwnFormatSize(std::span<const uint8_t> head) {
    if (const auto psd = ReadPsdHeader(head)) return std::make_pair(psd->width, psd->height);
    if (const auto tga = ReadTgaHeader(head)) return std::make_pair(uint32_t{tga->width}, uint32_t{tga->height});
    return std::nullopt;
}

std::optional<Image> DecodeTga(std::span<const uint8_t> b, std::string* error) {
    const auto header = ReadTgaHeader(b);
    if (!header) return Fail(error, "TGA の画像ではないか、壊れています");
    const TgaHeader& h = *header;
    const uint64_t pixels = uint64_t{h.width} * h.height;
    if (pixels > kMaxPixels) return Fail(error, std::format("画像の大きさが正しくありません ({} x {})", h.width, h.height));
    const int alphaBits = h.descriptor & 15;
    size_t at = kTgaHeader + h.idLength;
    std::vector<Rgba> map;
    if (h.mapType == 1) {
        const size_t entry = static_cast<size_t>(h.mapEntryBits + 7) / 8, bytes = entry * h.mapLength;
        if (at > b.size() || bytes > b.size() - at) return Fail(error, "TGA を読み切れませんでした (途中で終わっています)");
        if (h.Look() == 1) {
            map.resize(h.mapLength);
            for (size_t i = 0; i < map.size(); ++i) map[i] = TgaColor(&b[at + i * entry], h.mapEntryBits, alphaBits > 0);
        }
        at += bytes;
    }
    const size_t unit = static_cast<size_t>(h.bits + 7) / 8;
    Image img;
    img.width = h.width;
    img.height = h.height;
    img.pixels.resize(static_cast<size_t>(pixels) * 4);
    const bool fromRight = (h.descriptor & 0x10) != 0, fromTop = (h.descriptor & 0x20) != 0;
    const bool mayBeClear = h.Look() != 3 && (h.Look() == 1 ? h.mapEntryBits : h.bits) != 24;
    bool anyAlpha = false;
    uint64_t done = 0;
    const auto put = [&](const Rgba& c) {
        const auto row = static_cast<size_t>(done / h.width), column = static_cast<size_t>(done % h.width);
        const size_t y = fromTop ? row : h.height - 1 - row, x = fromRight ? h.width - 1 - column : column;
        std::memcpy(&img.pixels[(y * h.width + x) * 4], c.data(), 4);
        anyAlpha = anyAlpha || c[3] != 0;
        ++done;
    };
    const auto color = [&](const uint8_t* p) -> Rgba {
        switch (h.Look()) {
            case 1: {
                const int index = (unit == 2 ? p[0] | (p[1] << 8) : p[0]) - h.mapFirst;
                return index >= 0 && static_cast<size_t>(index) < map.size() ? map[static_cast<size_t>(index)] : Rgba{0, 0, 0, 255};
            }
            case 2: return TgaColor(p, h.bits, alphaBits > 0);
            default: return {p[0], p[0], p[0], unit == 2 ? p[1] : uint8_t{255}};  // (16 ビットの灰色 = 灰色 + アルファ)
        }
    };
    while (done < pixels) {
        size_t count = static_cast<size_t>(pixels - done);
        bool repeat = false;
        if (h.Rle()) {
            if (at >= b.size()) break;
            const uint8_t packet = b[at++];
            repeat = (packet & 0x80) != 0;
            count = std::min<size_t>(count, static_cast<size_t>(packet & 0x7F) + 1);
        }
        if (repeat) {
            if (at > b.size() || unit > b.size() - at) break;
            const Rgba c = color(&b[at]);
            at += unit;
            for (size_t i = 0; i < count; ++i) put(c);
        } else {
            if (at > b.size() || count * unit > b.size() - at) break;
            for (size_t i = 0; i < count; ++i, at += unit) put(color(&b[at]));
        }
    }
    if (done < pixels) return Fail(error, "TGA を読み切れませんでした (途中で終わっています)");
    // アルファが全部 0 の TGA は、アルファを使っていないソフトが書いた物 (何も見えない絵にしない)。
    if (mayBeClear && !anyAlpha) {
        for (size_t i = 3; i < img.pixels.size(); i += 4) img.pixels[i] = 255;
    }
    return img;
}

std::optional<Image> DecodePsd(std::span<const uint8_t> b, std::string* error) {
    const auto header = ReadPsdHeader(b);
    if (!header) return Fail(error, "Photoshop の画像 (PSD) ではないか、壊れています");
    const PsdHeader& h = *header;
    if (h.width == 0 || h.height == 0 || uint64_t{h.width} * h.height > kMaxPixels) {
        return Fail(error, std::format("画像の大きさが正しくありません ({} x {})", h.width, h.height));
    }
    // 色のチャンネルの数 (0: 読めない色の種類)。
    enum Mode { Bitmap = 0, Gray = 1, Indexed = 2, Rgb = 3, Cmyk = 4, Duotone = 8 };
    const int colors = h.mode == Rgb ? 3 : h.mode == Cmyk ? 4 : h.mode == Bitmap || h.mode == Gray || h.mode == Indexed || h.mode == Duotone ? 1 : 0;
    if (colors == 0) return Fail(error, "この PSD の色の種類 (Lab など) はまだ読めません。Photoshop で RGB カラーにして保存してください");
    const bool depthOk = h.mode == Bitmap ? h.depth == 1 : h.depth == 8 || h.depth == 16 || h.depth == 32;
    if (!depthOk || h.channels < colors || h.channels > 56) return Fail(error, "この PSD の色の深さ、またはチャンネルの数は読めません");

    Reader r{b, kPsdHeader};
    const auto colorData = r.Take(r.U32());
    const auto resources = r.Take(r.U32());
    const auto layers = r.Take(r.Length(h.big));
    if (!r.ok) return Fail(error, "PSD を読み切れませんでした (途中で終わっています)");
    if (h.mode == Indexed && colorData.size() < 768) return Fail(error, "PSD の色の表が壊れています");
    if (!HasRealComposite(resources)) {
        return Fail(error, "この PSD には重ねた絵が入っていません。Photoshop の環境設定の「PSD および PSB ファイルの互換性を優先」を「常に」にして保存し直してください");
    }
    // レイヤーの数がマイナス = 重ねた絵の 1 つ目の余分なチャンネルが、絵の透明さ。レイヤーの無い絵の余分なチャンネルは
    // 「アルファチャンネル」(ゲームの絵で透明さに使う)。それ以外 (レイヤーがあって数がプラス) は選択範囲の保存: 使わない。
    bool transparent = false, noLayers = true;
    {
        Reader l{layers};
        const uint64_t info = layers.empty() ? 0 : l.Length(h.big);
        if (l.ok && info >= 2) {
            const auto count = static_cast<int16_t>(l.U16());
            transparent = count < 0;
            noLayers = count == 0;
        }
    }
    const bool alpha = h.channels > colors && (transparent || noLayers);

    const uint16_t packing = r.U16();
    if (!r.ok || packing > 1) return Fail(error, "PSD の重ねた絵の圧縮のしかたが読めません");
    const size_t w = h.width, rows = h.height, line = (w * static_cast<size_t>(h.depth) + 7) / 8;
    std::vector<uint32_t> lengths;
    if (packing == 1) {
        lengths.resize(rows * static_cast<size_t>(h.channels));
        if (!r.Has(uint64_t{lengths.size()} * (h.big ? 4 : 2))) return Fail(error, "PSD を読み切れませんでした (途中で終わっています)");
        for (uint32_t& n : lengths) n = h.big ? r.U32() : r.U16();
    }
    const int used = colors + (alpha ? 1 : 0);
    // チャンネルごとに 8 ビットで (1 チャンネルが丸ごと続く)。
    std::vector<std::vector<uint8_t>> planes(static_cast<size_t>(used));
    std::vector<uint8_t> unpacked(line);
    for (int c = 0; c < used; ++c) {
        std::vector<uint8_t>& plane = planes[static_cast<size_t>(c)];
        plane.resize(w * rows);
        for (size_t y = 0; y < rows; ++y) {
            std::span<const uint8_t> row;
            if (packing == 1) {
                const auto packed = r.Take(lengths[static_cast<size_t>(c) * rows + y]);
                if (!r.ok || !UnpackBits(packed, unpacked)) return Fail(error, "PSD を読み切れませんでした (途中で壊れています)");
                row = unpacked;
            } else {
                row = r.Take(line);
                if (!r.ok) return Fail(error, "PSD を読み切れませんでした (途中で終わっています)");
            }
            uint8_t* to = &plane[y * w];
            switch (h.depth) {
                case 1:
                    for (size_t x = 0; x < w; ++x) to[x] = (row[x / 8] >> (7 - x % 8)) & 1 ? 0 : 255;  // (1 = 黒)
                    break;
                case 8: std::memcpy(to, row.data(), w); break;
                case 16:
                    for (size_t x = 0; x < w; ++x) to[x] = static_cast<uint8_t>((Be16(&row[x * 2]) * 255u + 32767u) / 65535u);
                    break;
                default:  // 32 ビット: 明るさがそのままの数 (リニア)。色は sRGB に、透明さはそのまま
                    for (size_t x = 0; x < w; ++x) {
                        const uint32_t bits = Be32(&row[x * 4]);
                        float v = 0;
                        std::memcpy(&v, &bits, 4);
                        v = std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 0.f;
                        if (c < colors) v = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f;
                        to[x] = static_cast<uint8_t>(v * 255.f + 0.5f);
                    }
                    break;
            }
        }
    }

    Image img;
    img.width = h.width;
    img.height = h.height;
    img.pixels.resize(w * rows * 4);
    for (size_t i = 0; i < w * rows; ++i) {
        uint8_t* p = &img.pixels[i * 4];
        const uint8_t first = planes[0][i];
        switch (h.mode) {
            case Rgb:
                for (size_t k = 0; k < 3; ++k) p[k] = planes[k][i];
                break;
            case Cmyk:  // (0 = インクが 100%)
                for (size_t k = 0; k < 3; ++k) p[k] = static_cast<uint8_t>(planes[k][i] * planes[3][i] / 255);
                break;
            case Indexed:
                for (size_t k = 0; k < 3; ++k) p[k] = colorData[k * 256 + first];
                break;
            default: p[0] = p[1] = p[2] = first; break;
        }
        p[3] = alpha ? planes[static_cast<size_t>(colors)][i] : 255;
        // 透明な絵の重ねた絵は、白い紙の上に置いた色で入っている: 白を引いて元の色に戻す。
        if (transparent && alpha && p[3] > 0 && p[3] < 255) {
            for (size_t k = 0; k < 3; ++k) {
                const int back = (p[k] - (255 - p[3])) * 255 / p[3];
                p[k] = static_cast<uint8_t>(std::clamp(back, 0, 255));
            }
        }
    }
    return img;
}

}  // namespace rm::platform
