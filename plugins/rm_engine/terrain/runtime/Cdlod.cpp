#include "rm_engine/terrain/runtime/Cdlod.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rm::terrain {

namespace {

int Cells(const TerrainData& t) { return std::max(t.size.chunksX, t.size.chunksZ) * kChunkCells; }

// 段の数: 一番上の段の節 1 つが地形の長い方の辺を覆う。
int LevelCount(const TerrainData& t) {
    int levels = 1;
    while (kPatchQuads * (1 << (levels - 1)) < Cells(t)) ++levels;
    return levels;
}

int NodeCells(int level) { return kPatchQuads << level; }

// 段 0 の節 (i, j) の点の高さの箱を測る (縁の点も)。
void MeasureLeaf(const TerrainData& t, int i, int j, float& lo, float& hi) {
    lo = std::numeric_limits<float>::max();
    hi = std::numeric_limits<float>::lowest();
    const int x0 = i * kPatchQuads, z0 = j * kPatchQuads;
    const int x1 = std::min(x0 + kPatchQuads, t.PointsX() - 1), z1 = std::min(z0 + kPatchQuads, t.PointsZ() - 1);
    for (int pz = z0; pz <= z1; ++pz) {
        for (int px = x0; px <= x1; ++px) {
            const float h = t.Point(px, pz);
            lo = std::min(lo, h);
            hi = std::max(hi, h);
        }
    }
    if (lo > hi) lo = hi = 0;
}

// 段 L (> 0) の節 (i, j) の箱 = 子の箱を合わせた物 (地形の外の子は飛ばす)。
void Merge(PatchBounds& b, int level, int i, int j) {
    const PatchBounds::Level& child = b.level[static_cast<size_t>(level - 1)];
    PatchBounds::Level& here = b.level[static_cast<size_t>(level)];
    float lo = std::numeric_limits<float>::max(), hi = std::numeric_limits<float>::lowest();
    for (int cj = j * 2; cj <= j * 2 + 1; ++cj) {
        for (int ci = i * 2; ci <= i * 2 + 1; ++ci) {
            if (ci >= child.nodesX || cj >= child.nodesZ) continue;
            const size_t k = static_cast<size_t>(cj * child.nodesX + ci);
            lo = std::min(lo, child.low[k]);
            hi = std::max(hi, child.high[k]);
        }
    }
    if (lo > hi) lo = hi = 0;
    const size_t k = static_cast<size_t>(j * here.nodesX + i);
    here.low[k] = lo;
    here.high[k] = hi;
}

float Distance(Vec3 p, Vec3 lo, Vec3 hi) {
    const float dx = std::max({lo.x - p.x, 0.f, p.x - hi.x});
    const float dy = std::max({lo.y - p.y, 0.f, p.y - hi.y});
    const float dz = std::max({lo.z - p.z, 0.f, p.z - hi.z});
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

struct Selector {
    const PatchBounds& b;
    const TerrainData& t;
    Vec3 origin;
    const LodView& v;
    const space3d::Frustum& frustum;
    std::vector<float> range;  // 段ごとの r_L
    std::vector<PatchPick>& out;

    // 段 L の節 (i, j) のワールドの箱。地形の外: false。
    bool Box(int level, int i, int j, Vec3& lo, Vec3& hi) const {
        const PatchBounds::Level& l = b.level[static_cast<size_t>(level)];
        if (i < 0 || j < 0 || i >= l.nodesX || j >= l.nodesZ) return false;
        const int cells = NodeCells(level);
        const float x0 = static_cast<float>(i * cells) * t.size.cell, z0 = static_cast<float>(j * cells) * t.size.cell;
        const float x1 = std::min(static_cast<float>((i + 1) * cells), static_cast<float>(t.PointsX() - 1)) * t.size.cell;
        const float z1 = std::min(static_cast<float>((j + 1) * cells), static_cast<float>(t.PointsZ() - 1)) * t.size.cell;
        const size_t k = static_cast<size_t>(j * l.nodesX + i);
        lo = {origin.x + x0, origin.y + l.low[k], origin.z + z0};
        hi = {origin.x + x1, origin.y + l.high[k], origin.z + z1};
        return true;
    }
    bool Seen(Vec3 lo, Vec3 hi) const { return space3d::BoxInFrustum(frustum, space3d::Bounds{lo, hi}); }

    void Add(int level, int x, int z, int quads) {
        PatchPick p;
        p.x = x;
        p.z = z;
        p.step = 1 << level;
        p.quads = quads;
        p.level = level;
        const float end = range[static_cast<size_t>(level)];
        const float before = level > 0 ? range[static_cast<size_t>(level - 1)] : 0.f;
        p.morphEnd = end;
        p.morphStart = std::isfinite(end) ? before + (end - before) * kPatchMorphFrom : std::numeric_limits<float>::max();
        if (!std::isfinite(p.morphEnd)) p.morphEnd = std::numeric_limits<float>::max();
        out.push_back(p);
    }

    // 段 L の節 (i, j)。範囲の外 (親が描く): false。
    bool Select(int level, int i, int j) {
        Vec3 lo, hi;
        if (!Box(level, i, j, lo, hi)) return true;  // (地形の外: 何も描かない)
        if (Distance(v.eye, lo, hi) > range[static_cast<size_t>(level)]) return false;
        if (!Seen(lo, hi)) return true;
        const int cells = NodeCells(level);
        if (level == 0 || Distance(v.eye, lo, hi) > range[static_cast<size_t>(level - 1)]) {
            Add(level, i * cells, j * cells, kPatchQuads);
            return true;
        }
        for (int cj = j * 2; cj <= j * 2 + 1; ++cj) {
            for (int ci = i * 2; ci <= i * 2 + 1; ++ci) {
                if (Select(level - 1, ci, cj)) continue;
                Vec3 clo, chi;
                if (Box(level - 1, ci, cj, clo, chi) && Seen(clo, chi)) Add(level, ci * (cells / 2), cj * (cells / 2), kPatchQuads / 2);
            }
        }
        return true;
    }
};

}  // namespace

PatchBounds BuildPatchBounds(const TerrainData& t) {
    PatchBounds b;
    b.levels = LevelCount(t);
    b.level.resize(static_cast<size_t>(b.levels));
    for (int l = 0; l < b.levels; ++l) {
        PatchBounds::Level& lv = b.level[static_cast<size_t>(l)];
        const int cells = NodeCells(l);
        lv.nodesX = (t.size.chunksX * kChunkCells + cells - 1) / cells;
        lv.nodesZ = (t.size.chunksZ * kChunkCells + cells - 1) / cells;
        lv.low.assign(static_cast<size_t>(lv.nodesX * lv.nodesZ), 0.f);
        lv.high.assign(lv.low.size(), 0.f);
        for (int j = 0; j < lv.nodesZ; ++j) {
            for (int i = 0; i < lv.nodesX; ++i) {
                if (l == 0) {
                    MeasureLeaf(t, i, j, lv.low[static_cast<size_t>(j * lv.nodesX + i)], lv.high[static_cast<size_t>(j * lv.nodesX + i)]);
                } else {
                    Merge(b, l, i, j);
                }
            }
        }
    }
    return b;
}

void UpdatePatchBounds(PatchBounds& b, const TerrainData& t, int chunk) {
    if (b.levels <= 0 || chunk < 0 || static_cast<size_t>(chunk) >= t.chunks.size()) return;
    const int cx = chunk % t.size.chunksX, cz = chunk / t.size.chunksX;
    // その区画の点 (と、それを縁に持つとなりの節: 1 点広げる) にかかる段 0 の節。
    const int px0 = std::max(cx * kChunkCells - 1, 0), pz0 = std::max(cz * kChunkCells - 1, 0);
    const int px1 = cx * kChunkCells + kChunkCells, pz1 = cz * kChunkCells + kChunkCells;
    int i0 = px0 / kPatchQuads, j0 = pz0 / kPatchQuads, i1 = px1 / kPatchQuads, j1 = pz1 / kPatchQuads;
    for (int l = 0; l < b.levels; ++l) {
        PatchBounds::Level& lv = b.level[static_cast<size_t>(l)];
        i1 = std::min(i1, lv.nodesX - 1);
        j1 = std::min(j1, lv.nodesZ - 1);
        for (int j = j0; j <= j1; ++j) {
            for (int i = i0; i <= i1; ++i) {
                if (l == 0) {
                    MeasureLeaf(t, i, j, lv.low[static_cast<size_t>(j * lv.nodesX + i)], lv.high[static_cast<size_t>(j * lv.nodesX + i)]);
                } else {
                    Merge(b, l, i, j);
                }
            }
        }
        i0 /= 2, j0 /= 2, i1 /= 2, j1 /= 2;
    }
}

bool AnyHoles(const TerrainData& t) {
    for (const auto& c : t.chunks) {
        if (c && !c->holes.empty()) return true;
    }
    return false;
}

void PackChunkHeights(const TerrainData& t, int chunk, bool holes, std::vector<uint16_t>& heights, std::vector<uint8_t>& holeBytes) {
    heights.clear();
    holeBytes.clear();
    if (chunk < 0 || static_cast<size_t>(chunk) >= t.chunks.size() || !t.chunks[static_cast<size_t>(chunk)]) return;
    const TerrainChunk& c = *t.chunks[static_cast<size_t>(chunk)];
    heights.resize(c.heights.size());
    for (size_t k = 0; k < c.heights.size(); ++k) heights[k] = Quantize(c.heights[k], t.size.low, t.size.high);
    if (holes) {
        holeBytes.assign(c.heights.size(), 0);
        for (size_t k = 0; k < c.holes.size() && k < holeBytes.size(); ++k) holeBytes[k] = c.holes[k] != 0 ? 255 : 0;
    }
}

void PackHeights(const TerrainData& t, bool holes, std::vector<uint16_t>& heights, std::vector<uint8_t>& holeBytes) {
    const size_t width = static_cast<size_t>(t.PointsX()), depth = static_cast<size_t>(t.PointsZ());
    heights.assign(width * depth, 0);
    holeBytes.assign(holes ? width * depth : 0, 0);
    std::vector<uint16_t> h;
    std::vector<uint8_t> o;
    for (size_t i = 0; i < t.chunks.size(); ++i) {
        PackChunkHeights(t, static_cast<int>(i), holes, h, o);
        const PointRect r = ChunkPointRect(t, static_cast<int>(i));
        if (h.size() != static_cast<size_t>(r.width) * static_cast<size_t>(r.depth)) continue;
        for (int j = 0; j < r.depth; ++j) {
            const size_t from = static_cast<size_t>(j) * static_cast<size_t>(r.width);
            const size_t to = static_cast<size_t>(r.z + j) * width + static_cast<size_t>(r.x);
            std::copy_n(h.begin() + static_cast<std::ptrdiff_t>(from), r.width, heights.begin() + static_cast<std::ptrdiff_t>(to));
            if (holes) std::copy_n(o.begin() + static_cast<std::ptrdiff_t>(from), r.width, holeBytes.begin() + static_cast<std::ptrdiff_t>(to));
        }
    }
}

bool ChunksNear(const TerrainData& t, float x, float z, float radius, int& x0, int& z0, int& x1, int& z1) {
    const float span = t.size.cell * static_cast<float>(kChunkCells);
    if (!(span > 0) || !(radius >= 0) || !std::isfinite(x) || !std::isfinite(z)) return false;
    const auto lo = [&](float v) { return static_cast<int>(std::floor((v - radius) / span)); };
    const auto hi = [&](float v) { return static_cast<int>(std::floor((v + radius) / span)); };
    if (hi(x) < 0 || hi(z) < 0 || lo(x) >= t.size.chunksX || lo(z) >= t.size.chunksZ) return false;
    x0 = std::max(lo(x), 0);
    z0 = std::max(lo(z), 0);
    x1 = std::min(hi(x), t.size.chunksX - 1);
    z1 = std::min(hi(z), t.size.chunksZ - 1);
    return true;
}

float PatchRange(const TerrainData& t, const LodView& v, int level) {
    if (v.orthographic || !(v.pixelsPerMeter > 0)) return std::numeric_limits<float>::infinity();
    const float diagonal = static_cast<float>(kPatchQuads) * t.size.cell * 1.4142136f;
    const float r0 = std::max(t.size.cell * v.pixelsPerMeter / (std::max(v.detail, 0.01f) * kPatchEdgePixels), 2.f * diagonal);
    return r0 * static_cast<float>(1 << level);
}

std::vector<PatchPick> SelectPatches(const PatchBounds& b, const TerrainData& t, Vec3 origin, const LodView& v, const space3d::Frustum& frustum) {
    std::vector<PatchPick> out;
    if (b.levels <= 0) return out;
    const int top = b.levels - 1;
    Selector s{b, t, origin, v, frustum, {}, out};
    if (v.orthographic || !(v.pixelsPerMeter > 0)) {
        // 平行投影 (と分からない): 全部を 1 つの段で。格子の 1 マスが 細かさ x 4 ピクセルを超えない一番粗い段。寄せない。
        int level = 0;
        if (v.pixelsPerMeter > 0) {
            while (level < top && t.size.cell * static_cast<float>(2 << level) * v.pixelsPerMeter <= std::max(v.detail, 0.01f) * kPatchEdgePixels) ++level;
        } else {
            level = std::min(top, 2);  // (分からない: 少し粗く)
        }
        s.range.assign(static_cast<size_t>(b.levels), std::numeric_limits<float>::infinity());
        const PatchBounds::Level& lv = b.level[static_cast<size_t>(level)];
        for (int j = 0; j < lv.nodesZ; ++j) {
            for (int i = 0; i < lv.nodesX; ++i) {
                Vec3 lo, hi;
                if (s.Box(level, i, j, lo, hi) && s.Seen(lo, hi)) s.Add(level, i * NodeCells(level), j * NodeCells(level), kPatchQuads);
            }
        }
        return out;
    }
    s.range.resize(static_cast<size_t>(b.levels));
    for (int l = 0; l < b.levels; ++l) s.range[static_cast<size_t>(l)] = l == top ? std::numeric_limits<float>::infinity() : PatchRange(t, v, l);
    const PatchBounds::Level& roots = b.level[static_cast<size_t>(top)];
    for (int j = 0; j < roots.nodesZ; ++j) {
        for (int i = 0; i < roots.nodesX; ++i) s.Select(top, i, j);
    }
    return out;
}

}  // namespace rm::terrain
