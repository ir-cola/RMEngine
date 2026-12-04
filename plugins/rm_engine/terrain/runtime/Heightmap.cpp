#include "rm_engine/terrain/runtime/Heightmap.h"

#include "rm_engine/terrain/runtime/TerrainFile.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>

namespace rm::terrain {

std::optional<HeightImage> ReadRaw16(std::string_view bytes, std::string* error) {
    auto fail = [&](std::string why) -> std::optional<HeightImage> {
        if (error) *error = std::move(why);
        return std::nullopt;
    };
    if (bytes.size() < 8 || bytes.size() % 2 != 0) return fail("RAW の大きさが 16 ビットの正方形の絵になりません");
    const size_t count = bytes.size() / 2;
    const auto side = static_cast<size_t>(std::llround(std::sqrt(static_cast<double>(count))));
    if (side * side != count) return fail(std::format("RAW が正方形ではありません ({} 画素)", count));
    HeightImage out;
    out.width = out.height = static_cast<int>(side);
    out.pixels.resize(count);
    for (size_t i = 0; i < count; ++i) {
        out.pixels[i] = static_cast<uint16_t>(static_cast<uint8_t>(bytes[i * 2]) | (static_cast<uint8_t>(bytes[i * 2 + 1]) << 8));
    }
    return out;
}

namespace {

// 絵の (fx, fy) (画素。左上が 0, 0) の値を双線形で (0..1)。
float Sample(const HeightImage& image, float fx, float fy) {
    const int w = image.width, h = image.height;
    fx = std::clamp(fx, 0.f, static_cast<float>(w - 1));
    fy = std::clamp(fy, 0.f, static_cast<float>(h - 1));
    const int x0 = std::min(static_cast<int>(fx), std::max(w - 2, 0)), y0 = std::min(static_cast<int>(fy), std::max(h - 2, 0));
    const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const float tx = fx - static_cast<float>(x0), ty = fy - static_cast<float>(y0);
    auto at = [&](int x, int y) { return static_cast<float>(image.pixels[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]) / 65535.f; };
    const float a = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * tx;
    const float b = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * tx;
    return a + (b - a) * ty;
}

}  // namespace

TerrainData ApplyHeightImage(const TerrainData& t, const HeightImage& image, float black, float white) {
    TerrainData out = t;
    if (image.width < 1 || image.height < 1 || image.pixels.size() != static_cast<size_t>(image.width) * static_cast<size_t>(image.height)) return out;
    const float spanX = static_cast<float>(std::max(t.PointsX() - 1, 1)), spanZ = static_cast<float>(std::max(t.PointsZ() - 1, 1));
    for (auto& slot : out.chunks) {
        auto c = std::make_shared<TerrainChunk>(*slot);
        for (int j = 0; j < c->depth; ++j) {
            for (int i = 0; i < c->width; ++i) {
                const int px = c->x * kChunkCells + i, pz = c->z * kChunkCells + j;
                const float fx = static_cast<float>(px) / spanX * static_cast<float>(image.width - 1);
                const float fy = (1.f - static_cast<float>(pz) / spanZ) * static_cast<float>(image.height - 1);  // (上の行 = +Z の端)
                const float h = black + (white - black) * Sample(image, fx, fy);
                c->heights[static_cast<size_t>(j * c->width + i)] = Dequantize(Quantize(h, t.size.low, t.size.high), t.size.low, t.size.high);
            }
        }
        c->version = NextChunkVersion();
        slot = std::move(c);
    }
    return out;
}

HeightImage HeightImageOf(const TerrainData& t, float black, float white) {
    HeightImage out;
    out.width = t.PointsX();
    out.height = t.PointsZ();
    out.pixels.resize(static_cast<size_t>(out.width) * static_cast<size_t>(out.height));
    const float span = white - black;
    for (int y = 0; y < out.height; ++y) {
        const int pz = out.height - 1 - y;
        for (int x = 0; x < out.width; ++x) {
            const float v = std::abs(span) > 1e-6f ? (t.Point(x, pz) - black) / span : 0.f;
            out.pixels[static_cast<size_t>(y) * static_cast<size_t>(out.width) + static_cast<size_t>(x)] =
                static_cast<uint16_t>(std::lround(std::clamp(v, 0.f, 1.f) * 65535.f));
        }
    }
    return out;
}

TerrainSize SizeForImage(const HeightImage& image, float cell, float low, float high) {
    TerrainSize s;
    s.cell = cell;
    s.low = low;
    s.high = high;
    auto chunks = [](int pixels) { return std::clamp((std::max(pixels, 2) - 1 + kChunkCells - 1) / kChunkCells, 1, kMaxChunksPerSide); };
    s.chunksX = chunks(image.width);
    s.chunksZ = chunks(image.height);
    return s;
}

}  // namespace rm::terrain
