// 地形の段階 5 (遠くを粗く。docs/TERRAIN.md 5-2): 段ごとの区画のメッシュ (点と三角形の数・頂点は元の点の高さ・穴)・
// スカート (外向き・深さ)・細かさの測り (段のずれが段のメッシュと元の高さの差の一番大きいもの・粗い段ほど大きい・
// すき間がスカートより小さい)・段の選び方 (近い区画ほど細かい・選んだ段の画面のずれが上限以下・穴・平行投影)。

#include "Test.h"

#include "rm_engine/space3d/runtime/View.h"
#include "rm_engine/terrain/runtime/ChunkMesh.h"
#include "rm_engine/terrain/runtime/Lod.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>

using namespace rm;
using namespace rm::terrain;
using rm::space3d::operator-;

namespace {

TerrainData MakeLodTerrain(const TerrainSize& size, const std::function<float(int px, int pz)>& height) {
    TerrainData t = NewTerrain(size, "土");
    for (auto& slot : t.chunks) {
        auto c = std::make_shared<TerrainChunk>(*slot);
        for (int j = 0; j < c->depth; ++j) {
            for (int i = 0; i < c->width; ++i) {
                const float h = height(c->x * kChunkCells + i, c->z * kChunkCells + j);
                c->heights[static_cast<size_t>(j * c->width + i)] = Dequantize(Quantize(h, size.low, size.high), size.low, size.high);
            }
        }
        c->version = NextChunkVersion();
        slot = std::move(c);
    }
    return t;
}

TerrainData Hilly() {
    TerrainSize size;
    size.chunksX = size.chunksZ = 3;
    return MakeLodTerrain(size, [](int px, int pz) {
        const float x = static_cast<float>(px), z = static_cast<float>(pz);
        return 20.f * std::sin(x * 0.03f) * std::cos(z * 0.025f) + 3.f * std::sin(x * 0.21f + z * 0.13f) + 0.4f * std::sin(x * 1.7f);
    });
}

// メッシュの三角形 (垂直なスカートは除く) のうち (x, z) を含むものの面の上の高さ。
std::optional<float> LodMeshHeight(const space3d::MeshData& m, float x, float z) {
    for (size_t k = 0; k + 2 < m.indices.size(); k += 3) {
        const Vec3 a = m.vertices[m.indices[k]].position, b = m.vertices[m.indices[k + 1]].position, c = m.vertices[m.indices[k + 2]].position;
        const float d = (b.z - c.z) * (a.x - c.x) + (c.x - b.x) * (a.z - c.z);
        if (std::fabs(d) < 1e-6f) continue;
        const float wa = ((b.z - c.z) * (x - c.x) + (c.x - b.x) * (z - c.z)) / d;
        const float wb = ((c.z - a.z) * (x - c.x) + (a.x - c.x) * (z - c.z)) / d;
        const float wc = 1.f - wa - wb;
        if (wa < -1e-5f || wb < -1e-5f || wc < -1e-5f) continue;
        return wa * a.y + wb * b.y + wc * c.y;
    }
    return std::nullopt;
}

}  // namespace

RM_TEST(TerrainLod_LevelMeshesThinThePoints) {
    const TerrainData t = Hilly();
    for (int level = 0; level < kLodLevels; ++level) {
        const int cells = kChunkCells >> level;
        const space3d::MeshData m = ChunkMesh(t, 1, 1, level);
        CHECK(m.vertices.size() == static_cast<size_t>((cells + 1) * (cells + 1)));
        CHECK(m.indices.size() == static_cast<size_t>(cells * cells * 6));
        // 頂点は元の点の高さそのまま (間引くだけ)。法線は段によらず同じ。
        const space3d::MeshData fine = ChunkMesh(t, 1, 1, 0);
        const int step = 1 << level;
        for (int j = 0; j <= cells; j += 3) {
            for (int i = 0; i <= cells; i += 5) {
                const space3d::MeshVertex& v = m.vertices[static_cast<size_t>(j * (cells + 1) + i)];
                const space3d::MeshVertex& f = fine.vertices[static_cast<size_t>(j * step * (kChunkCells + 1) + i * step)];
                CHECK(v.position.x == f.position.x && v.position.y == f.position.y && v.position.z == f.position.z);
                CHECK(v.normal.x == f.normal.x && v.normal.y == f.normal.y && v.normal.z == f.normal.z);
                CHECK(v.uv.x == f.uv.x && v.uv.y == f.uv.y);
            }
        }
    }
}

RM_TEST(TerrainLod_SkirtsHangDownAndFaceOutward) {
    const TerrainData t = Hilly();
    for (const int level : {0, 2, 4}) {
        const int cells = kChunkCells >> level;
        const space3d::MeshData plain = ChunkMesh(t, 1, 0, level);
        const space3d::MeshData m = ChunkMesh(t, 1, 0, level, 1.5f);
        // 縁のマス 1 つにつき、垂らした頂点 2 つと三角形 2 つ。
        CHECK(m.vertices.size() == plain.vertices.size() + static_cast<size_t>(4 * cells * 2));
        CHECK(m.indices.size() == plain.indices.size() + static_cast<size_t>(4 * cells * 6));
        const Vec3 center{t.size.cell * kChunkCells * 0.5f, 0, t.size.cell * kChunkCells * 0.5f};
        for (size_t k = plain.indices.size(); k < m.indices.size(); k += 3) {
            const Vec3 a = m.vertices[m.indices[k]].position, b = m.vertices[m.indices[k + 1]].position, c = m.vertices[m.indices[k + 2]].position;
            const Vec3 normal = space3d::Cross(b - a, c - a);
            const Vec3 mid{(a.x + b.x + c.x) / 3.f - center.x, 0, (a.z + b.z + c.z) / 3.f - center.z};
            CHECK(std::fabs(normal.y) < 1e-4f);              // 垂直
            CHECK(space3d::Dot(normal, mid) > 0);             // 外向き
        }
        for (size_t v = plain.vertices.size(); v < m.vertices.size(); v += 2) {
            // 垂らした頂点は縁の頂点の真下 1.5 m。
            bool found = false;
            for (const space3d::MeshVertex& top : plain.vertices) {
                if (top.position.x == m.vertices[v].position.x && top.position.z == m.vertices[v].position.z) {
                    found = std::fabs(top.position.y - 1.5f - m.vertices[v].position.y) < 1e-4f;
                    break;
                }
            }
            CHECK(found);
        }
        CHECK(m.min.y <= plain.min.y - 1.5f + 1e-4f);
    }
}

RM_TEST(TerrainLod_ErrorIsTheLargestGapToTheLevelMesh) {
    const TerrainData t = Hilly();
    const ChunkLod lod = MeasureChunk(t, 1, 1);
    CHECK(lod.error[0] == 0.f);
    for (int level = 1; level < kLodLevels; ++level) CHECK(lod.error[static_cast<size_t>(level)] >= lod.error[static_cast<size_t>(level - 1)]);
    CHECK(lod.error[4] > 1.f);  // (この起伏なら 16 マスおきは 1 m 以上ずれる)
    for (int level = 1; level < kLodLevels; ++level) {
        const space3d::MeshData m = ChunkMesh(t, 1, 1, level);
        float worst = 0;
        for (int j = 0; j <= kChunkCells; ++j) {
            for (int i = 0; i <= kChunkCells; ++i) {
                const std::optional<float> h = LodMeshHeight(m, static_cast<float>(i) * t.size.cell, static_cast<float>(j) * t.size.cell);
                CHECK(h.has_value());
                if (h) worst = std::max(worst, std::fabs(*h - t.Point(kChunkCells + i, kChunkCells + j)));
            }
        }
        // 測りは段のメッシュの本当のずれ (粗い段ほど大きいようにそろえるので、それ以上)。
        CHECK(worst <= lod.error[static_cast<size_t>(level)] + 1e-3f);
        if (level == 1) CHECK(std::fabs(worst - lod.error[1]) < 1e-3f);
    }
    // 平らな地形はずれ 0。高さの範囲・低い所と高い所。
    TerrainSize size;
    const TerrainData flat = MakeLodTerrain(size, [](int, int) { return 7.f; });
    const ChunkLod f = MeasureChunk(flat, 2, 3);
    CHECK(f.error[4] < 0.01f && std::fabs(f.low - 7.f) < 0.01f && std::fabs(f.high - 7.f) < 0.01f && !f.holes);
    CHECK(lod.low < lod.high);
}

RM_TEST(TerrainLod_SkirtCoversTheGapBetweenLevels) {
    const TerrainData t = Hilly();
    // 区画 (0, 1) と (1, 1) の縁 (x = 64 マス) で、どの段とどの段が並んでも、縁の線の差はどちらのスカートより小さい。
    const ChunkLod west = MeasureChunk(t, 0, 1), east = MeasureChunk(t, 1, 1);
    float gap = 0;
    for (int a = 0; a < kLodLevels; ++a) {
        for (int b = 0; b < kLodLevels; ++b) {
            const space3d::MeshData ma = ChunkMesh(t, 0, 1, a), mb = ChunkMesh(t, 1, 1, b);
            for (int j = 0; j <= kChunkCells; ++j) {
                const float z = static_cast<float>(j) * t.size.cell;
                const std::optional<float> ha = LodMeshHeight(ma, kChunkCells * t.size.cell - 1e-4f, z);
                const std::optional<float> hb = LodMeshHeight(mb, 1e-4f, z);
                CHECK(ha && hb);
                if (ha && hb) gap = std::max(gap, std::fabs(*ha - *hb));
            }
        }
    }
    CHECK(gap > 0.1f);  // (段が違えば本当にすき間ができる)
    CHECK(gap <= west.skirt && gap <= east.skirt);
}

RM_TEST(TerrainLod_NearChunksAreFinerAndStayUnderTheLimit) {
    const TerrainData t = Hilly();
    const ChunkLod lod = MeasureChunk(t, 1, 1);
    const space3d::Mat4 projection = space3d::Perspective(60, 16.f / 9.f, 0.1f, 5000);
    const Vec3 lo{0, lod.low, 0}, hi{64, lod.high, 64};
    int previous = 0;
    for (const float distance : {0.f, 10.f, 50.f, 200.f, 800.f, 3000.f, 20000.f}) {
        const Vec3 eye{32, lod.high + 2.f, 64 + distance};
        const space3d::Mat4 view = space3d::LookAt(eye, {32, 0, 32}, {0, 1, 0});
        const LodView v = MakeLodView(view, projection, 720, 2.f);
        CHECK(std::fabs(v.eye.x - eye.x) < 1e-2f && std::fabs(v.eye.z - eye.z) < 1e-2f && !v.orthographic);
        const int level = ChooseLevel(lod, lo, hi, v);
        CHECK(level >= previous);  // 遠いほど粗い (細かくならない)
        previous = level;
        // 選んだ段のずれは画面で 2 px 以下。1 つ粗い段なら 2 px を超える。
        const float d = std::sqrt(distance * distance + 4.f);
        const float perMeter = v.pixelsPerMeter / std::max(d, 1e-3f);
        if (distance > 0) CHECK(lod.error[static_cast<size_t>(level)] * perMeter <= 2.f + 1e-3f);
        if (level + 1 < kLodLevels) CHECK(lod.error[static_cast<size_t>(level + 1)] * perMeter > 2.f);
    }
    CHECK(previous == kLodLevels - 1);  // (とても遠い区画は一番粗い)
    // 区画の箱の中のカメラ・絵の大きさが分からない: 段 0。細かさを大きくすると粗くなる。
    const space3d::Mat4 nearView = space3d::LookAt({32, lod.low + 1.f, 32}, {40, 0, 40}, {0, 1, 0});
    CHECK(ChooseLevel(lod, lo, hi, MakeLodView(nearView, projection, 720, 2.f)) == 0);
    const space3d::Mat4 farView = space3d::LookAt({32, 10, 600}, {32, 0, 32}, {0, 1, 0});
    CHECK(ChooseLevel(lod, lo, hi, MakeLodView(farView, projection, 0, 2.f)) == 0);
    CHECK(ChooseLevel(lod, lo, hi, MakeLodView(farView, projection, 720, 64.f)) >= ChooseLevel(lod, lo, hi, MakeLodView(farView, projection, 720, 2.f)));
}

RM_TEST(TerrainLod_HolesKeepTheFinestLevelAndOrthographicIgnoresDistance) {
    TerrainData t = Hilly();
    {
        auto c = std::make_shared<TerrainChunk>(t.Chunk(1, 1));
        c->holes.assign(c->heights.size(), 0);
        c->holes[static_cast<size_t>(10 * c->width + 10)] = 1;
        c->version = NextChunkVersion();
        t.chunks[static_cast<size_t>(1 * t.size.chunksX + 1)] = c;
    }
    const ChunkLod holed = MeasureChunk(t, 1, 1);
    CHECK(holed.holes);
    const space3d::Mat4 projection = space3d::Perspective(60, 16.f / 9.f, 0.1f, 50000);
    const space3d::Mat4 farView = space3d::LookAt({32, 10, 20000}, {32, 0, 32}, {0, 1, 0});
    const LodView far = MakeLodView(farView, projection, 720, 2.f);
    CHECK(ChooseLevel(holed, {0, holed.low, 0}, {64, holed.high, 64}, far) == 0);
    // 穴のとなりの区画 (縁の点に穴は無い) は粗くできる。
    const ChunkLod next = MeasureChunk(t, 2, 2);
    CHECK(!next.holes && ChooseLevel(next, {128, next.low, 128}, {192, next.high, 192}, far) > 0);
    // 平行投影: 場所によらず、1 m が何ピクセルかだけで決まる。
    const space3d::Mat4 ortho = space3d::Orthographic(-500, 500, -300, 300, 0.5f, 1.f);
    const LodView o1 = MakeLodView(space3d::LookAt({0, 50, 0}, {0, 0, 0}, {0, 0, 1}), ortho, 600, 2.f);
    const LodView o2 = MakeLodView(space3d::LookAt({5000, 50, 5000}, {5000, 0, 5000}, {0, 0, 1}), ortho, 600, 2.f);
    CHECK(o1.orthographic && std::fabs(o1.pixelsPerMeter - 1.f) < 1e-4f);
    CHECK(ChooseLevel(next, {128, next.low, 128}, {192, next.high, 192}, o1) == ChooseLevel(next, {128, next.low, 128}, {192, next.high, 192}, o2));
}
