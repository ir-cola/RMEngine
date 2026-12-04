#include "rm_engine/terrain/runtime/Lod.h"

#include "rm_engine/space3d/runtime/View.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rm::terrain {

namespace {

// 段のマス (I, J) の中の場所 (fx, fz: 0..1) の、段の三角形の上の高さ。TerrainData.h と同じ分け方。
float CoarseHeight(float h00, float h10, float h01, float h11, float fx, float fz) {
    if (fx >= fz) return h00 + fx * (h10 - h00) + fz * (h11 - h10);  // 東南 (0,0)-(1,1)-(1,0)
    return h00 + fz * (h01 - h00) + fx * (h11 - h01);                 // 北西 (0,0)-(0,1)-(1,1)
}

}  // namespace

ChunkLod MeasureChunk(const TerrainData& t, int cx, int cz) {
    constexpr int n = kChunkCells + 1;
    const int px0 = cx * kChunkCells, pz0 = cz * kChunkCells;
    std::array<float, n * n> h{};
    ChunkLod lod;
    lod.low = std::numeric_limits<float>::max();
    lod.high = std::numeric_limits<float>::lowest();
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const float v = t.Point(px0 + i, pz0 + j);
            h[static_cast<size_t>(j * n + i)] = v;
            lod.low = std::min(lod.low, v);
            lod.high = std::max(lod.high, v);
            lod.holes = lod.holes || t.Hole(px0 + i, pz0 + j);
        }
    }
    auto at = [&](int i, int j) { return h[static_cast<size_t>(j * n + i)]; };
    float edge = 0;  // 縁の点と段の縁の線との差の一番大きいもの
    for (int level = 1; level < kLodLevels; ++level) {
        const int step = 1 << level;
        const float inv = 1.f / static_cast<float>(step);
        float worst = 0;
        for (int j = 0; j < n; ++j) {
            const int cj = std::min(j / step, kChunkCells / step - 1);
            const float fz = static_cast<float>(j - cj * step) * inv;
            for (int i = 0; i < n; ++i) {
                const int ci = std::min(i / step, kChunkCells / step - 1);
                const float fx = static_cast<float>(i - ci * step) * inv;
                const int i0 = ci * step, j0 = cj * step;
                const float c = CoarseHeight(at(i0, j0), at(i0 + step, j0), at(i0, j0 + step), at(i0 + step, j0 + step), fx, fz);
                const float d = std::fabs(at(i, j) - c);
                worst = std::max(worst, d);
                if (i == 0 || j == 0 || i == n - 1 || j == n - 1) edge = std::max(edge, d);
            }
        }
        lod.error[static_cast<size_t>(level)] = std::max(worst, lod.error[static_cast<size_t>(level - 1)]);
    }
    // すき間は 2 つの区画の縁の線の差 (どちらも縁の点との差が edge まで) なので 2 x edge まで。少しの余り (マスの 5 %)。
    lod.skirt = 2.f * edge + 0.05f * t.size.cell;
    return lod;
}

LodView MakeLodView(const space3d::Mat4& view, const space3d::Mat4& projection, float viewHeight, float detail) {
    LodView v;
    v.detail = std::max(detail, 0.01f);
    v.orthographic = projection.m[3][3] != 0.f;  // (透視は [2][3] = 1・[3][3] = 0: View.cpp)
    if (const std::optional<space3d::Mat4> inv = space3d::Inverse(view)) v.eye = {inv->m[3][0], inv->m[3][1], inv->m[3][2]};
    const float scale = std::fabs(projection.m[1][1]);
    if (viewHeight > 0 && std::isfinite(scale) && scale > 0) v.pixelsPerMeter = 0.5f * viewHeight * scale;
    return v;
}

int ChooseLevel(const ChunkLod& lod, Vec3 boxMin, Vec3 boxMax, const LodView& v) {
    if (lod.holes || !(v.pixelsPerMeter > 0)) return 0;
    float perMeter = v.pixelsPerMeter;  // ずれ 1 m が何ピクセルか
    if (!v.orthographic) {
        const float dx = std::max({boxMin.x - v.eye.x, 0.f, v.eye.x - boxMax.x});
        const float dy = std::max({boxMin.y - v.eye.y, 0.f, v.eye.y - boxMax.y});
        const float dz = std::max({boxMin.z - v.eye.z, 0.f, v.eye.z - boxMax.z});
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!(distance > 1e-3f)) return 0;
        perMeter /= distance;
    }
    int level = 0;
    for (int l = 1; l < kLodLevels; ++l) {
        if (lod.error[static_cast<size_t>(l)] * perMeter <= v.detail) level = l;
        else break;
    }
    return level;
}

}  // namespace rm::terrain
