#include "rm_engine/terrain/runtime/TerrainMaps.h"

#include "rm_engine/terrain/runtime/Cdlod.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <utility>

namespace rm::terrain {

namespace {

// 点を 1 つずつ詰める (高さ・穴・重み)。区画の層の場所 (ChunkSlots) は区画が変わったときだけ引き直す (点ごとに引くと
// 8192 マスの粗い絵の 400 万点で遅い)。
class PointPacker {
public:
    PointPacker(const TerrainData& t, bool holes, std::vector<uint16_t>& heights, std::vector<uint8_t>& holeBytes, std::vector<uint8_t>& first,
                std::vector<uint8_t>& second)
        : t_(t), holes_(holes), heights_(heights), holeBytes_(holeBytes), first_(first), second_(second) {}
    // 点 (px, pz) (地形の外の点は一番近い端の点) を `k` 番に。
    void Pack(int px, int pz, size_t k) {
        px = std::clamp(px, 0, t_.PointsX() - 1);
        pz = std::clamp(pz, 0, t_.PointsZ() - 1);
        const int cx = OwnerChunk(px, t_.size.chunksX), cz = OwnerChunk(pz, t_.size.chunksZ);
        const int chunk = cz * t_.size.chunksX + cx;
        const TerrainChunk& c = *t_.chunks[static_cast<size_t>(chunk)];
        if (chunk != chunk_) {
            chunk_ = chunk;
            slots_ = ChunkSlots(t_, c);
        }
        const size_t at = static_cast<size_t>((pz - cz * kChunkCells) * c.width + (px - cx * kChunkCells));
        heights_[k] = Quantize(c.heights[at], t_.size.low, t_.size.high);
        if (holes_) holeBytes_[k] = c.Hole(px - cx * kChunkCells, pz - cz * kChunkCells) ? 255 : 0;
        const PointWeights w = ChunkPointWeights(c, slots_, at);
        std::copy_n(w.begin(), 4, first_.begin() + static_cast<std::ptrdiff_t>(k * 4));
        std::copy_n(w.begin() + 4, 4, second_.begin() + static_cast<std::ptrdiff_t>(k * 4));
    }

private:
    const TerrainData& t_;
    bool holes_;
    std::vector<uint16_t>& heights_;
    std::vector<uint8_t>& holeBytes_;
    std::vector<uint8_t>& first_;
    std::vector<uint8_t>& second_;
    int chunk_ = -1;
    std::vector<int> slots_;
};

void Resize(size_t n, bool holes, std::vector<uint16_t>& heights, std::vector<uint8_t>& holeBytes, std::vector<uint8_t>& first,
            std::vector<uint8_t>& second) {
    heights.assign(n, 0);
    holeBytes.assign(holes ? n : 0, 0);
    first.assign(n * 4, 0);
    second.assign(n * 4, 0);
}

}  // namespace

MapLayout LayoutOf(const TerrainData& t) {
    MapLayout l;
    const int points = std::max(t.PointsX(), t.PointsZ());
    while ((points - 1) / l.stride + 1 > kCoarseMaxPoints) l.stride *= 2;
    // (点の数 - 1 は 64 の倍数で、stride は 64 以下の 2 の累乗: 割り切れる)
    l.coarseX = (t.PointsX() - 1) / l.stride + 1;
    l.coarseZ = (t.PointsZ() - 1) / l.stride + 1;
    l.paged = l.stride > 1;
    return l;
}

size_t MapBytes(const MapLayout& l, size_t pages, bool holes) {
    const size_t perPoint = 2 + 8 + (holes ? 1 : 0);  // 高さ 16 ビット・重み RGBA 2 枚・穴 8 ビット
    const size_t coarse = static_cast<size_t>(l.coarseX) * static_cast<size_t>(l.coarseZ) * perPoint;
    const size_t page = static_cast<size_t>(kPagePoints) * kPagePoints * perPoint;
    return coarse + (l.paged ? pages * page : 0);
}

void PackCoarse(const TerrainData& t, const MapLayout& l, PointRect r, bool holes, std::vector<uint16_t>& heights, std::vector<uint8_t>& holeBytes,
                std::vector<uint8_t>& first, std::vector<uint8_t>& second) {
    r.width = std::max(std::min(r.width, l.coarseX - r.x), 0);
    r.depth = std::max(std::min(r.depth, l.coarseZ - r.z), 0);
    Resize(static_cast<size_t>(r.width) * static_cast<size_t>(r.depth), holes, heights, holeBytes, first, second);
    PointPacker pack(t, holes, heights, holeBytes, first, second);
    for (int j = 0; j < r.depth; ++j) {
        for (int i = 0; i < r.width; ++i) {
            pack.Pack((r.x + i) * l.stride, (r.z + j) * l.stride, static_cast<size_t>(j) * static_cast<size_t>(r.width) + static_cast<size_t>(i));
        }
    }
}

PointRect CoarseRectOf(const TerrainData& t, const MapLayout& l, int chunk) {
    const PointRect p = ChunkPointRect(t, chunk);
    // 粗い点 i の地形の点 = i x stride。p.x .. p.x + width - 1 に入る i。
    const auto first = [&](int v) { return (v + l.stride - 1) / l.stride; };
    PointRect r;
    r.x = first(p.x);
    r.z = first(p.z);
    r.width = std::max((p.x + p.width - 1) / l.stride - r.x + 1, 0);
    r.depth = std::max((p.z + p.depth - 1) / l.stride - r.z + 1, 0);
    return r;
}

void PackPage(const TerrainData& t, int cx, int cz, bool holes, std::vector<uint16_t>& heights, std::vector<uint8_t>& holeBytes,
              std::vector<uint8_t>& first, std::vector<uint8_t>& second) {
    Resize(static_cast<size_t>(kPagePoints) * kPagePoints, holes, heights, holeBytes, first, second);
    const int px0 = cx * kChunkCells, pz0 = cz * kChunkCells;
    PointPacker pack(t, holes, heights, holeBytes, first, second);
    for (int j = 0; j < kPagePoints; ++j) {
        for (int i = 0; i < kPagePoints; ++i) pack.Pack(px0 + i, pz0 + j, static_cast<size_t>(j * kPagePoints + i));
    }
}

uint64_t PageKey(const TerrainData& t, int cx, int cz) {
    uint64_t h = 1469598103934665603ull;  // (FNV-1a。無い区画は 0)
    const auto mix = [&](uint64_t v) {
        for (int b = 0; b < 8; ++b) h = (h ^ ((v >> (b * 8)) & 0xFF)) * 1099511628211ull;
    };
    for (int z = cz; z <= cz + 1; ++z) {
        for (int x = cx; x <= cx + 1; ++x) {
            const bool inside = x >= 0 && z >= 0 && x < t.size.chunksX && z < t.size.chunksZ;
            mix(inside && t.chunks[static_cast<size_t>(z * t.size.chunksX + x)] ? t.Chunk(x, z).version : 0);
        }
    }
    for (const TerrainLayer& layer : t.layers) mix(static_cast<uint32_t>(layer.id));
    mix(std::bit_cast<uint32_t>(t.size.low));
    mix(std::bit_cast<uint32_t>(t.size.high));
    return h == 0 ? 1 : h;
}

float PageRange(const TerrainData& t, const LodView& v, const MapLayout& l, float orthoHalf) {
    if (!l.paged) return 0;
    const float margin = kPageMarginChunks * t.size.cell * static_cast<float>(kChunkCells);
    if (v.orthographic) return std::max(orthoHalf, 0.f) + margin;
    int fine = 0;  // 格子の 1 マスが stride 点より細かい一番粗い段 (stride = 2^(fine + 1))
    while ((2 << fine) < l.stride) ++fine;
    const float r = PatchRange(t, v, fine);
    return std::isfinite(r) ? r + margin : std::numeric_limits<float>::infinity();
}

std::vector<int> WantedPages(const TerrainData& t, float eyeX, float eyeZ, float range, size_t limit) {
    std::vector<int> out;
    if (!(range > 0) || limit == 0) return out;
    int x0 = 0, z0 = 0, x1 = -1, z1 = -1;
    if (!ChunksNear(t, eyeX, eyeZ, std::min(range, 1e7f), x0, z0, x1, z1)) return out;
    const float span = t.size.cell * static_cast<float>(kChunkCells);
    std::vector<std::pair<float, int>> near;
    for (int cz = z0; cz <= z1; ++cz) {
        for (int cx = x0; cx <= x1; ++cx) {
            const float lx = static_cast<float>(cx) * span, lz = static_cast<float>(cz) * span;
            const float dx = std::max({lx - eyeX, 0.f, eyeX - (lx + span)}), dz = std::max({lz - eyeZ, 0.f, eyeZ - (lz + span)});
            const float d = dx * dx + dz * dz;
            if (d <= range * range) near.emplace_back(d, cz * t.size.chunksX + cx);
        }
    }
    std::sort(near.begin(), near.end());
    for (size_t k = 0; k < near.size() && k < limit; ++k) out.push_back(near[k].second);
    return out;
}

}  // namespace rm::terrain
