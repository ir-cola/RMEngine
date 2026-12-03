#include "rm_engine/terrain/runtime/ChunkMesh.h"

#include <algorithm>
#include <cmath>

namespace rm::terrain {

Vec3 ChunkCorner(const TerrainData& t, int cx, int cz) {
    const float span = t.size.cell * static_cast<float>(kChunkCells);
    return {static_cast<float>(cx) * span, 0, static_cast<float>(cz) * span};
}

space3d::MeshData ChunkMesh(const TerrainData& t, int cx, int cz) {
    constexpr int n = kChunkCells + 1;  // 1 辺の頂点
    const float s = t.size.cell;
    const int px0 = cx * kChunkCells, pz0 = cz * kChunkCells;
    const float uScale = 1.f / static_cast<float>(t.PointsX() - 1), vScale = 1.f / static_cast<float>(t.PointsZ() - 1);
    space3d::MeshData m;
    m.vertices.reserve(static_cast<size_t>(n * n));
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const int px = px0 + i, pz = pz0 + j;
            // 法線: 左右と前後の点の高さの差 (地形の端では片側だけ)。
            const int l = std::max(px - 1, 0), r = std::min(px + 1, t.PointsX() - 1);
            const int b = std::max(pz - 1, 0), f = std::min(pz + 1, t.PointsZ() - 1);
            const float dhx = (t.Point(r, pz) - t.Point(l, pz)) / (static_cast<float>(r - l) * s);
            const float dhz = (t.Point(px, f) - t.Point(px, b)) / (static_cast<float>(f - b) * s);
            const float len = std::sqrt(dhx * dhx + 1.f + dhz * dhz);
            space3d::MeshVertex v;
            v.position = {static_cast<float>(i) * s, t.Point(px, pz), static_cast<float>(j) * s};
            v.normal = {-dhx / len, 1.f / len, -dhz / len};
            v.uv = {static_cast<float>(px) * uScale, static_cast<float>(pz) * vScale};
            m.vertices.push_back(v);
        }
    }
    m.indices.reserve(static_cast<size_t>(kChunkCells * kChunkCells * 6));
    for (int j = 0; j < kChunkCells; ++j) {
        for (int i = 0; i < kChunkCells; ++i) {
            const uint32_t p00 = static_cast<uint32_t>(j * n + i), p10 = p00 + 1, p01 = p00 + n, p11 = p01 + 1;
            m.indices.insert(m.indices.end(), {p00, p11, p10});  // 東南
            m.indices.insert(m.indices.end(), {p00, p01, p11});  // 北西
        }
    }
    m.parts = {space3d::MeshPart{0, static_cast<uint32_t>(m.indices.size()), 0}};
    space3d::ComputeBounds(m);
    return m;
}

}  // namespace rm::terrain
