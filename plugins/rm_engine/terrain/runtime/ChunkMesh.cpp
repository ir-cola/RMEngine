#include "rm_engine/terrain/runtime/ChunkMesh.h"

#include "rm_engine/space3d/runtime/View.h"

#include <algorithm>
#include <cmath>

namespace rm::terrain {

using space3d::operator-;

Vec3 ChunkCorner(const TerrainData& t, int cx, int cz) {
    const float span = t.size.cell * static_cast<float>(kChunkCells);
    return {static_cast<float>(cx) * span, 0, static_cast<float>(cz) * span};
}

namespace {

// 点 (px, pz) の頂点 (区画の角 (px0, pz0) から)。法線はいつも全部の点の高さの差から (段によらない)。
space3d::MeshVertex PointVertex(const TerrainData& t, int px, int pz, int px0, int pz0) {
    const float s = t.size.cell;
    const float uScale = 1.f / static_cast<float>(t.PointsX() - 1), vScale = 1.f / static_cast<float>(t.PointsZ() - 1);
    // 法線: 左右と前後の点の高さの差 (地形の端では片側だけ)。
    const int l = std::max(px - 1, 0), r = std::min(px + 1, t.PointsX() - 1);
    const int b = std::max(pz - 1, 0), f = std::min(pz + 1, t.PointsZ() - 1);
    const float dhx = (t.Point(r, pz) - t.Point(l, pz)) / (static_cast<float>(r - l) * s);
    const float dhz = (t.Point(px, f) - t.Point(px, b)) / (static_cast<float>(f - b) * s);
    const float len = std::sqrt(dhx * dhx + 1.f + dhz * dhz);
    space3d::MeshVertex v;
    v.position = {static_cast<float>(px - px0) * s, t.Point(px, pz), static_cast<float>(pz - pz0) * s};
    v.normal = {-dhx / len, 1.f / len, -dhz / len};
    v.uv = {static_cast<float>(px) * uScale, static_cast<float>(pz) * vScale};
    return v;
}

}  // namespace

space3d::MeshData ChunkMesh(const TerrainData& t, int cx, int cz, int level, float skirt) {
    level = std::clamp(level, 0, kLodLevels - 1);
    const int step = 1 << level;
    const int cells = kChunkCells / step;  // 1 辺の段のマス
    const int n = cells + 1;               // 1 辺の頂点
    const int px0 = cx * kChunkCells, pz0 = cz * kChunkCells;
    space3d::MeshData m;
    m.vertices.reserve(static_cast<size_t>(n * n + (skirt > 0 ? 4 * n : 0)));
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) m.vertices.push_back(PointVertex(t, px0 + i * step, pz0 + j * step, px0, pz0));
    }
    m.indices.reserve(static_cast<size_t>(cells * cells * 6 + (skirt > 0 ? 4 * cells * 6 : 0)));
    for (int j = 0; j < cells; ++j) {
        for (int i = 0; i < cells; ++i) {
            const uint32_t p00 = static_cast<uint32_t>(j * n + i), p10 = p00 + 1, p01 = p00 + static_cast<uint32_t>(n), p11 = p01 + 1;
            // 穴: 角の点のどれかが穴の三角形は描かない (HeightAt・Raycast と同じ決まり)。
            const int px = px0 + i * step, pz = pz0 + j * step;
            const bool h00 = t.Hole(px, pz), h11 = t.Hole(px + step, pz + step);
            if (!h00 && !h11 && !t.Hole(px + step, pz)) m.indices.insert(m.indices.end(), {p00, p11, p10});  // 東南
            if (!h00 && !h11 && !t.Hole(px, pz + step)) m.indices.insert(m.indices.end(), {p00, p01, p11});  // 北西
        }
    }
    if (skirt > 0) {
        // 4 つの縁: 縁の頂点 (格子の番号) の並びと外の向き。垂らした頂点は同じ場所・法線で、高さだけ skirt m 下。
        struct Edge {
            int i0, j0, di, dj;  // 縁の始まりの格子の点と進む向き
            Vec3 out;            // 外の向き
        };
        const Edge edges[4] = {{0, 0, 1, 0, {0, 0, -1}}, {cells, 0, 0, 1, {1, 0, 0}}, {cells, cells, -1, 0, {0, 0, 1}}, {0, cells, 0, -1, {-1, 0, 0}}};
        for (const Edge& e : edges) {
            for (int k = 0; k < cells; ++k) {
                const int ia = e.i0 + e.di * k, ja = e.j0 + e.dj * k, ib = ia + e.di, jb = ja + e.dj;
                if (t.Hole(px0 + ia * step, pz0 + ja * step) || t.Hole(px0 + ib * step, pz0 + jb * step)) continue;
                const uint32_t a = static_cast<uint32_t>(ja * n + ia), b = static_cast<uint32_t>(jb * n + ib);
                const auto base = static_cast<uint32_t>(m.vertices.size());
                for (const uint32_t top : {a, b}) {
                    space3d::MeshVertex v = m.vertices[top];
                    v.position.y -= skirt;
                    m.vertices.push_back(v);
                }
                const uint32_t a2 = base, b2 = base + 1;
                // 表 (Cross(b - a, c - a) の向き) を外へ向ける。
                const Vec3 pa = m.vertices[a].position, pb = m.vertices[b].position, pb2 = m.vertices[b2].position;
                if (space3d::Dot(space3d::Cross(pb - pa, pb2 - pa), e.out) > 0) {
                    m.indices.insert(m.indices.end(), {a, b, b2, a, b2, a2});
                } else {
                    m.indices.insert(m.indices.end(), {a, b2, b, a, a2, b2});
                }
            }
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
