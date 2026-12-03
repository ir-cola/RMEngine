#include "rm_engine/terrain/runtime/TerrainData.h"

#include "base/Base64.h"
#include "rm_engine/terrain/runtime/TerrainBake.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <format>
#include <numbers>

namespace rm::terrain {

uint64_t NextChunkVersion() {
    static std::atomic<uint64_t> next{0};
    return ++next;
}

float TerrainData::Point(int px, int pz) const {
    px = std::clamp(px, 0, PointsX() - 1);
    pz = std::clamp(pz, 0, PointsZ() - 1);
    // 持ち主の区画: 端の 1 列は端の区画のもの。
    const int cx = std::min(px / kChunkCells, size.chunksX - 1), cz = std::min(pz / kChunkCells, size.chunksZ - 1);
    const TerrainChunk& c = Chunk(cx, cz);
    return c.heights[static_cast<size_t>((pz - cz * kChunkCells) * c.width + (px - cx * kChunkCells))];
}

uint16_t Quantize(float height, float low, float high) {
    if (!(high > low) || !std::isfinite(height)) return 0;
    const float t = std::clamp((height - low) / (high - low), 0.f, 1.f);
    return static_cast<uint16_t>(std::lround(t * 65535.f));
}

float Dequantize(uint16_t value, float low, float high) { return low + (high - low) * (static_cast<float>(value) / 65535.f); }

std::optional<std::string> SizeProblem(const TerrainSize& s) {
    if (!(s.cell >= kMinCell - 1e-6f && s.cell <= kMaxCell + 1e-6f)) return std::format("マスの大きさは {} 〜 {} m です ({} m)", kMinCell, kMaxCell, s.cell);
    if (s.chunksX < 1 || s.chunksZ < 1 || s.chunksX > kMaxChunksPerSide || s.chunksZ > kMaxChunksPerSide) {
        return std::format("区画の数は 1 辺 1 〜 {} です ({} x {})", kMaxChunksPerSide, s.chunksX, s.chunksZ);
    }
    if (!std::isfinite(s.low) || !std::isfinite(s.high) || !(s.high > s.low)) return std::format("高さの範囲の上が下より高くありません ({} 〜 {} m)", s.low, s.high);
    return std::nullopt;
}

namespace {

TerrainSize SizeOf(const TerrainFile& f) { return {f.cell, f.chunksX, f.chunksZ, f.low, f.high}; }

}  // namespace

std::optional<TerrainData> DecodeTerrain(const TerrainFile& file, std::string* error) {
    auto fail = [&](std::string why) -> std::optional<TerrainData> {
        if (error) *error = std::move(why);
        return std::nullopt;
    };
    TerrainData t;
    t.size = SizeOf(file);
    if (auto problem = SizeProblem(t.size)) return fail(std::move(*problem));
    t.layers = file.layers;
    t.chunks.resize(static_cast<size_t>(t.size.chunksX * t.size.chunksZ));
    for (const TerrainChunkFile& cf : file.chunks) {
        if (cf.x < 0 || cf.z < 0 || cf.x >= t.size.chunksX || cf.z >= t.size.chunksZ) {
            return fail(std::format("区画 ({}, {}) が地形の外にあります (区画は {} x {})", cf.x, cf.z, t.size.chunksX, t.size.chunksZ));
        }
        auto& slot = t.chunks[static_cast<size_t>(cf.z * t.size.chunksX + cf.x)];
        if (slot) return fail(std::format("区画 ({}, {}) が 2 つあります", cf.x, cf.z));
        const auto bytes = DecodeBase64(cf.heights);
        if (!bytes) return fail(std::format("区画 ({}, {}) の高さが base64 として読めません", cf.x, cf.z));
        auto c = std::make_shared<TerrainChunk>();
        c->x = cf.x;
        c->z = cf.z;
        c->width = OwnedPoints(cf.x, t.size.chunksX);
        c->depth = OwnedPoints(cf.z, t.size.chunksZ);
        const size_t count = static_cast<size_t>(c->width) * static_cast<size_t>(c->depth);
        if (bytes->size() != count * 2) {
            return fail(std::format("区画 ({}, {}) の高さの数が合いません ({} 個のはずが {} バイト)", cf.x, cf.z, count, bytes->size()));
        }
        c->heights.resize(count);
        for (size_t i = 0; i < count; ++i) {
            const uint16_t v = static_cast<uint16_t>((*bytes)[i * 2] | ((*bytes)[i * 2 + 1] << 8));
            c->heights[i] = Dequantize(v, t.size.low, t.size.high);
        }
        c->version = NextChunkVersion();
        slot = std::move(c);
    }
    for (int cz = 0; cz < t.size.chunksZ; ++cz) {
        for (int cx = 0; cx < t.size.chunksX; ++cx) {
            if (!t.chunks[static_cast<size_t>(cz * t.size.chunksX + cx)]) return fail(std::format("区画 ({}, {}) がありません", cx, cz));
        }
    }
    return t;
}

TerrainFile EncodeTerrain(const TerrainData& data) {
    TerrainFile f;
    f.cell = data.size.cell;
    f.chunksX = data.size.chunksX;
    f.chunksZ = data.size.chunksZ;
    f.low = data.size.low;
    f.high = data.size.high;
    f.layers = data.layers;
    f.chunks.reserve(data.chunks.size());
    std::string raw;
    for (const auto& c : data.chunks) {
        raw.resize(c->heights.size() * 2);
        for (size_t i = 0; i < c->heights.size(); ++i) {
            const uint16_t v = Quantize(c->heights[i], data.size.low, data.size.high);
            raw[i * 2] = static_cast<char>(v & 0xFF);
            raw[i * 2 + 1] = static_cast<char>(v >> 8);
        }
        f.chunks.push_back({c->x, c->z, EncodeBase64(raw)});
    }
    return f;
}

std::optional<TerrainData> ReadTerrain(std::string_view bytes, std::string* error) {
    if (IsBakedTerrain(bytes)) return ReadBakedTerrain(bytes, error);
    const auto file = ReadTerrainFile(bytes, error);
    if (!file) return std::nullopt;
    return DecodeTerrain(*file, error);
}

float SampleHeight(float u, float v, float width) {
    constexpr float kTwoPi = 2.f * std::numbers::pi_v<float>;
    auto bump = [&](float cu, float cv, float spread) { return std::exp(-((u - cu) * (u - cu) + (v - cv) * (v - cv)) / spread); };
    const float h = 3.f * std::sin(u * kTwoPi * 4.f) * std::sin(v * kTwoPi * 3.f)  // なだらかな波 (± 3 m)
                    + 45.f * bump(0.75f, 0.72f, 0.012f)                              // 北東の大きな丘
                    + 25.f * bump(0.22f, 0.80f, 0.008f)                              // 北西の小さな丘
                    - 10.f * bump(0.30f, 0.30f, 0.010f);                             // 南西の谷
    // 真ん中 (0.5, 0.5) はほぼ 0 m (置いた所に物を置ける)。小さな地形は低く (512 m で 1 倍)。
    return h * std::min(1.f, width / 512.f);
}

TerrainData NewTerrain(const TerrainSize& size, const std::string& layerName) {
    TerrainData t;
    t.size = size;
    TerrainLayer layer;
    layer.id = 1;
    layer.name = layerName;
    t.layers.push_back(std::move(layer));
    const float width = t.Width();
    const float pointsX = static_cast<float>(t.PointsX() - 1), pointsZ = static_cast<float>(t.PointsZ() - 1);
    for (int cz = 0; cz < size.chunksZ; ++cz) {
        for (int cx = 0; cx < size.chunksX; ++cx) {
            auto c = std::make_shared<TerrainChunk>();
            c->x = cx;
            c->z = cz;
            c->width = OwnedPoints(cx, size.chunksX);
            c->depth = OwnedPoints(cz, size.chunksZ);
            c->heights.resize(static_cast<size_t>(c->width * c->depth));
            for (int j = 0; j < c->depth; ++j) {
                for (int i = 0; i < c->width; ++i) {
                    const float u = static_cast<float>(cx * kChunkCells + i) / pointsX, v = static_cast<float>(cz * kChunkCells + j) / pointsZ;
                    // (ファイルに書くと 16 ビットになる: 同じ値で持つ)
                    const float h = SampleHeight(u, v, width);
                    c->heights[static_cast<size_t>(j * c->width + i)] = Dequantize(Quantize(h, size.low, size.high), size.low, size.high);
                }
            }
            c->version = NextChunkVersion();
            t.chunks.push_back(std::move(c));
        }
    }
    return t;
}

namespace {

// (x, z) のマスと、その中の場所 (0..1)。地形の外: false。
bool CellOf(const TerrainData& t, float x, float z, int& cx, int& cz, float& fx, float& fz) {
    if (!std::isfinite(x) || !std::isfinite(z)) return false;
    const float gx = x / t.size.cell, gz = z / t.size.cell;
    const float maxX = static_cast<float>(t.PointsX() - 1), maxZ = static_cast<float>(t.PointsZ() - 1);
    if (gx < 0 || gz < 0 || gx > maxX || gz > maxZ) return false;
    cx = std::min(static_cast<int>(gx), t.PointsX() - 2);
    cz = std::min(static_cast<int>(gz), t.PointsZ() - 2);
    fx = gx - static_cast<float>(cx);
    fz = gz - static_cast<float>(cz);
    return true;
}

}  // namespace

std::optional<float> HeightAt(const TerrainData& t, float x, float z) {
    int cx = 0, cz = 0;
    float fx = 0, fz = 0;
    if (!CellOf(t, x, z, cx, cz, fx, fz)) return std::nullopt;
    const float h00 = t.Point(cx, cz), h11 = t.Point(cx + 1, cz + 1);
    if (fx >= fz) {  // 東南: (x, z)・(x + 1, z + 1)・(x + 1, z)
        const float h10 = t.Point(cx + 1, cz);
        return h00 + fx * (h10 - h00) + fz * (h11 - h10);
    }
    const float h01 = t.Point(cx, cz + 1);  // 北西: (x, z)・(x, z + 1)・(x + 1, z + 1)
    return h00 + fz * (h01 - h00) + fx * (h11 - h01);
}

std::optional<Vec3> NormalAt(const TerrainData& t, float x, float z) {
    int cx = 0, cz = 0;
    float fx = 0, fz = 0;
    if (!CellOf(t, x, z, cx, cz, fx, fz)) return std::nullopt;
    const float s = t.size.cell;
    const float h00 = t.Point(cx, cz), h11 = t.Point(cx + 1, cz + 1);
    // 面の傾き: 高さが x に dhx、z に dhz ずつ変わる面の上向きの法線は (-dhx, 1, -dhz) の向き。
    float dhx = 0, dhz = 0;
    if (fx >= fz) {
        const float h10 = t.Point(cx + 1, cz);
        dhx = (h10 - h00) / s;
        dhz = (h11 - h10) / s;
    } else {
        const float h01 = t.Point(cx, cz + 1);
        dhz = (h01 - h00) / s;
        dhx = (h11 - h01) / s;
    }
    const float len = std::sqrt(dhx * dhx + 1.f + dhz * dhz);
    return Vec3{-dhx / len, 1.f / len, -dhz / len};
}

}  // namespace rm::terrain
