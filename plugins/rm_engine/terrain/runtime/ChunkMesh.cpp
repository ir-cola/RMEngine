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
            // 穴: 角の点のどれかが穴の三角形は描かない (HeightAt・Raycast と同じ決まり)。
            const int px = px0 + i, pz = pz0 + j;
            const bool h00 = t.Hole(px, pz), h11 = t.Hole(px + 1, pz + 1);
            if (!h00 && !h11 && !t.Hole(px + 1, pz)) m.indices.insert(m.indices.end(), {p00, p11, p10});  // 東南
            if (!h00 && !h11 && !t.Hole(px, pz + 1)) m.indices.insert(m.indices.end(), {p00, p01, p11});  // 北西
        }
    }
    m.parts = {space3d::MeshPart{0, static_cast<uint32_t>(m.indices.size()), 0}};
    space3d::ComputeBounds(m);
    return m;
}

uint64_t ChunkMeshKey(const TerrainData& t, int cx, int cz) {
    uint64_t h = 1469598103934665603ull;  // (FNV-1a で版を混ぜる。無い区画は 0)
    for (int z = cz - 1; z <= cz + 1; ++z) {
        for (int x = cx - 1; x <= cx + 1; ++x) {
            const bool inside = x >= 0 && z >= 0 && x < t.size.chunksX && z < t.size.chunksZ;
            const uint64_t v = inside ? t.Chunk(x, z).version : 0;
            for (int b = 0; b < 8; ++b) h = (h ^ ((v >> (b * 8)) & 0xFF)) * 1099511628211ull;
        }
    }
    return h;
}

}  // namespace rm::terrain
