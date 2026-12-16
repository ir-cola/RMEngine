// 地形の段階 10 の残り「区画ごとの絵」(docs/TERRAIN.md 12 章・terrain の TerrainMaps.h): 広さごとの粗い絵の点の間 (2048 マス
// までは 1 = 前と同じ)・GPU のバイト数 (8192 マスで前の 670 MB より小さい)・粗い絵の点 (stride の倍数の点)・区画の粗い点の
// 四角 (区画が持つ点だけ・全部の区画で重ならず覆う)・区画の絵 (65 点四方: 東と北のとなりの端の点も・地形の外は端の点)・
// 区画の絵の印 (自分・東・北・北東の版で変わり、西では変わらない)・要る区画 (近い順・距離の中・上限)・要る距離 (粗い絵だけの
// 地形は 0・細かい節の届く距離より遠い)。

#include "Test.h"

#include "rm_engine/terrain/runtime/Cdlod.h"
#include "rm_engine/terrain/runtime/Lod.h"
#include "rm_engine/terrain/runtime/Splat.h"
#include "rm_engine/terrain/runtime/TerrainData.h"
#include "rm_engine/terrain/runtime/TerrainMaps.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

using namespace rm;
using namespace rm::terrain;

namespace {

// 大きさだけの地形 (区画の中身を持たない: 分け方だけを調べる)。
TerrainData SizeOnly(int chunks, float cell = 1.f) {
    TerrainData t;
    t.size.cell = cell;
    t.size.chunksX = t.size.chunksZ = chunks;
    return t;
}

// 点 (px, pz) の高さが px + 2 pz の 0.1 倍 (どの点も違う高さ) で、穴と塗りのある 3 x 2 区画の地形。
TerrainData Ramp() {
    TerrainData t = NewTerrain({1.f, 3, 2, -10.f, 100.f}, "土");
    AddLayer(t, "草地");
    for (auto& slot : t.chunks) {
        auto c = std::make_shared<TerrainChunk>(*slot);
        for (int j = 0; j < c->depth; ++j) {
            for (int i = 0; i < c->width; ++i) {
                c->heights[static_cast<size_t>(j * c->width + i)] = 0.1f * static_cast<float>(c->x * kChunkCells + i + 2 * (c->z * kChunkCells + j));
            }
        }
        c->version = NextChunkVersion();
        slot = std::move(c);
    }
    auto c = std::make_shared<TerrainChunk>(*t.chunks[1]);  // (区画 (1, 0) の点 (70, 6) が穴・2 つ目の層)
    c->holes.assign(c->heights.size(), 0);
    c->holes[static_cast<size_t>(6 * c->width + 6)] = 1;
    c->layers = {1, 2};
    c->weights.assign(c->heights.size() * 2, 0);
    for (size_t k = 0; k < c->heights.size(); ++k) c->weights[k * 2] = 255;
    c->weights[static_cast<size_t>(6 * c->width + 7) * 2] = 55;
    c->weights[static_cast<size_t>(6 * c->width + 7) * 2 + 1] = 200;
    c->version = NextChunkVersion();
    t.chunks[1] = std::move(c);
    return t;
}

}  // namespace

// 広さごとの粗い絵: 2048 マスまでは全部の点 (区画の絵を使わない)、それより大きいと 1 辺が 2049 点を超えない 2 の累乗おき。
// GPU のバイト数は 8192 マスで前 (全部の点の高さ・穴・重み: 約 738 MB) の 1 割より小さい。
RM_TEST(TerrainMaps_LayoutByTerrainSize) {
    const MapLayout small = LayoutOf(SizeOnly(8));
    CHECK(small.stride == 1 && !small.paged && small.coarseX == 513 && small.coarseZ == 513);
    const MapLayout limit = LayoutOf(SizeOnly(32));  // 2048 マス
    CHECK(limit.stride == 1 && !limit.paged && limit.coarseX == 2049);
    const MapLayout four = LayoutOf(SizeOnly(64));  // 4096 マス
    CHECK(four.stride == 2 && four.paged && four.coarseX == 2049);
    const MapLayout eight = LayoutOf(SizeOnly(128));  // 8192 マス
    CHECK(eight.stride == 4 && eight.paged && eight.coarseX == 2049 && eight.coarseZ == 2049);
    TerrainData wide = SizeOnly(128);
    wide.size.chunksZ = 3;  // (横長: 長い辺で決める)
    const MapLayout w = LayoutOf(wide);
    CHECK(w.stride == 4 && w.coarseX == 2049 && w.coarseZ == 49);
    const size_t before = static_cast<size_t>(8193) * 8193 * 11;
    const size_t now = MapBytes(eight, kMaxPages, true);
    CHECK(now < before / 10 && now > MapBytes(eight, 0, true));
    CHECK(MapBytes(small, kMaxPages, false) == static_cast<size_t>(513) * 513 * 10);  // (区画の絵を使わない地形は数えない)
}

// 粗い絵の点 = 地形の stride の倍数の点 (高さ・穴・重み)。区画の粗い点の四角は、その区画が持つ点のうち stride の倍数の点だけで、
// 全部の区画の四角が重ならずに粗い絵を覆う。区画の四角だけを詰めた物は、全体を詰めた物の同じ所と同じ。
RM_TEST(TerrainMaps_CoarsePointsAndChunkRectangles) {
    const TerrainData t = Ramp();
    for (const int stride : {1, 2, 4}) {
        MapLayout l;
        l.stride = stride;
        l.coarseX = (t.PointsX() - 1) / stride + 1;
        l.coarseZ = (t.PointsZ() - 1) / stride + 1;
        l.paged = stride > 1;
        std::vector<uint16_t> heights;
        std::vector<uint8_t> holes, first, second;
        PackCoarse(t, l, {0, 0, l.coarseX, l.coarseZ}, true, heights, holes, first, second);
        CHECK(heights.size() == static_cast<size_t>(l.coarseX * l.coarseZ) && holes.size() == heights.size() && first.size() == heights.size() * 4);
        bool same = true;
        for (int j = 0; j < l.coarseZ; j += 7) {
            for (int i = 0; i < l.coarseX; i += 5) {
                const size_t k = static_cast<size_t>(j * l.coarseX + i);
                same = same && heights[k] == Quantize(t.Point(i * stride, j * stride), t.size.low, t.size.high);
                same = same && (holes[k] != 0) == t.Hole(i * stride, j * stride);
                const PointWeights w = WeightsAt(t, i * stride, j * stride);
                same = same && first[k * 4] == w[0] && first[k * 4 + 1] == w[1];
            }
        }
        CHECK(same);
        if (stride == 2) CHECK(holes[static_cast<size_t>(3 * l.coarseX + 35)] == 255 && first[static_cast<size_t>(3 * l.coarseX + 35) * 4] == 255);
        std::vector<int> covered(static_cast<size_t>(l.coarseX * l.coarseZ), 0);
        bool parts = true;
        for (int c = 0; c < static_cast<int>(t.chunks.size()); ++c) {
            const PointRect r = CoarseRectOf(t, l, c);
            const PointRect owned = ChunkPointRect(t, c);
            std::vector<uint16_t> h;
            std::vector<uint8_t> o, a, b;
            PackCoarse(t, l, r, true, h, o, a, b);
            for (int j = 0; j < r.depth; ++j) {
                for (int i = 0; i < r.width; ++i) {
                    const int px = (r.x + i) * stride, pz = (r.z + j) * stride;
                    parts = parts && px >= owned.x && px < owned.x + owned.width && pz >= owned.z && pz < owned.z + owned.depth;
                    ++covered[static_cast<size_t>((r.z + j) * l.coarseX + r.x + i)];
                    parts = parts && h[static_cast<size_t>(j * r.width + i)] == heights[static_cast<size_t>((r.z + j) * l.coarseX + r.x + i)];
                }
            }
        }
        CHECK(parts);
        bool once = true;
        for (const int n : covered) once = once && n == 1;
        CHECK(once);
    }
}

// 区画の絵: 区画の角の点から 65 x 65 点。東と北の端の列は、となりの区画の点 (地形の外は一番近い端の点)。
RM_TEST(TerrainMaps_PagesHoldTheNeighbourEdge) {
    const TerrainData t = Ramp();
    std::vector<uint16_t> heights;
    std::vector<uint8_t> holes, first, second;
    PackPage(t, 0, 0, true, heights, holes, first, second);
    CHECK(heights.size() == static_cast<size_t>(kPagePoints * kPagePoints) && holes.size() == heights.size() && first.size() == heights.size() * 4);
    const auto at = [&](int i, int j) { return heights[static_cast<size_t>(j * kPagePoints + i)]; };
    CHECK(at(0, 0) == Quantize(t.Point(0, 0), t.size.low, t.size.high));
    CHECK(at(64, 3) == Quantize(t.Point(64, 3), t.size.low, t.size.high));  // (東のとなりの区画の点)
    CHECK(at(5, 64) == Quantize(t.Point(5, 64), t.size.low, t.size.high));  // (北のとなり)
    PackPage(t, 1, 0, true, heights, holes, first, second);
    CHECK(holes[static_cast<size_t>(6 * kPagePoints + 6)] == 255 && holes[static_cast<size_t>(6 * kPagePoints + 5)] == 0);
    CHECK(first[static_cast<size_t>(6 * kPagePoints + 7) * 4 + 1] == 200);  // (2 つ目の層)
    PackPage(t, 2, 1, false, heights, holes, first, second);  // (北東の端の区画: 地形の外は端の点)
    CHECK(holes.empty() && at(64, 64) == Quantize(t.Point(192, 128), t.size.low, t.size.high) && at(63, 64) == Quantize(t.Point(191, 128), t.size.low, t.size.high));
}

// 区画の絵の印: 区画の絵は自分・東・北・北東の区画の点を読むので、その版で変わる。西・南の区画では変わらない。層の並びでも変わる。
RM_TEST(TerrainMaps_PageKeyFollowsTheChunksItReads) {
    TerrainData t = Ramp();
    const uint64_t before = PageKey(t, 1, 0);
    const auto touch = [&](int index) {
        auto c = std::make_shared<TerrainChunk>(*t.chunks[static_cast<size_t>(index)]);
        c->version = NextChunkVersion();
        t.chunks[static_cast<size_t>(index)] = std::move(c);
    };
    touch(0);  // 西
    CHECK(PageKey(t, 1, 0) == before);
    touch(5);  // 北東
    const uint64_t afterNe = PageKey(t, 1, 0);
    CHECK(afterNe != before && afterNe != 0);
    touch(2);  // 東
    CHECK(PageKey(t, 1, 0) != afterNe);
    const uint64_t k = PageKey(t, 1, 0);
    AddLayer(t, "岩");
    CHECK(PageKey(t, 1, 0) != k);
}

// 要る区画: 目から区画の四角までの横の距離が範囲の中の物を近い順に、上限まで。要る距離は、粗い絵だけの地形は 0、区画の絵を
// 使う地形は細かい節の届く距離 + 区画 1.5 個 (平行投影: 画面の半分 + 区画 1.5 個)。
RM_TEST(TerrainMaps_WantedPagesNearestFirst) {
    const TerrainData t = SizeOnly(16);  // 1024 m 四方
    const std::vector<int> near = WantedPages(t, 100.f, 100.f, 70.f, 100);
    CHECK(!near.empty() && near.front() == 1 * 16 + 1);  // (目のいる区画 (1, 1) が先)
    bool inside = true;
    for (const int c : near) {
        const int cx = c % 16, cz = c / 16;
        const float dx = std::max({cx * 64.f - 100.f, 0.f, 100.f - (cx + 1) * 64.f}), dz = std::max({cz * 64.f - 100.f, 0.f, 100.f - (cz + 1) * 64.f});
        inside = inside && dx * dx + dz * dz <= 70.f * 70.f;
    }
    CHECK(inside && near.size() == 9u);
    CHECK(WantedPages(t, 100.f, 100.f, 70.f, 4).size() == 4u && WantedPages(t, 100.f, 100.f, 0.f, 10).empty());
    CHECK(WantedPages(t, -500.f, 100.f, 70.f, 10).empty());  // (地形の外の遠く)
    LodView v;
    v.eye = {100, 50, 100};
    v.pixelsPerMeter = 1000.f;
    CHECK(PageRange(SizeOnly(8), v, LayoutOf(SizeOnly(8)), 0.f) == 0.f);
    const TerrainData big = SizeOnly(128);
    const MapLayout l = LayoutOf(big);
    const float r = PageRange(big, v, l, 0.f);
    CHECK(std::isfinite(r) && r >= PatchRange(big, v, 0) + kPageMarginChunks * 64.f - 0.01f);
    LodView ortho = v;
    ortho.orthographic = true;
    CHECK(PageRange(big, ortho, l, 300.f) == 300.f + kPageMarginChunks * 64.f);
}
