// 地形の段階 6 (草木。docs/TERRAIN.md 5-3): 草木の種類のファイル (.rmfoliage の往復・知らないキー・違うファイル)・地形の
// ファイルとの往復 (濃さ・1 本ずつ・種類の並び)・Undo の詰め方 (PackChunk)・焼いた形 (FOLK・DENS・PLNT)・ばらまき方
// (同じ入力で同じ場所・濃さ 0 で 0 本・濃さに比例・区画の外に出ない・穴に生えない・区画の分け方によらない)・遠い区画の本数・
// 筆 (濃さを塗る・減らす・1 本ずつ置く・間隔・消す)・種類を消す・区画を足す。

#include "Test.h"

#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/terrain/runtime/Brush.h"
#include "rm_engine/terrain/runtime/Foliage.h"
#include "rm_engine/terrain/runtime/TerrainBake.h"
#include "rm_engine/terrain/runtime/TerrainData.h"
#include "rm_engine/terrain_x_physics/runtime/TerrainShapes.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>

using namespace rm;
using namespace rm::terrain;

namespace {

bool Close(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

// 平らな地形 (2 x 2 区画・マス 1 m) と草木の種類 1 つ (番号 1)。
TerrainData FlatWithFoliage() {
    TerrainSize size;
    size.chunksX = size.chunksZ = 2;
    TerrainData t = NewTerrain(size, "土");
    for (auto& slot : t.chunks) {
        auto c = std::make_shared<TerrainChunk>(*slot);
        std::fill(c->heights.begin(), c->heights.end(), Dequantize(Quantize(2.f, size.low, size.high), size.low, size.high));
        c->version = NextChunkVersion();
        slot = std::move(c);
    }
    AssetRef kind;
    kind.guid = "grass-guid";
    AddFoliage(t, kind);
    return t;
}

// 区画 (cx, cz) の全部の点の種類 `id` の濃さを `v` に。
void FillDensity(TerrainData& t, int cx, int cz, int id, uint8_t v) {
    auto& slot = t.chunks[static_cast<size_t>(cz * t.size.chunksX + cx)];
    auto c = std::make_shared<TerrainChunk>(*slot);
    const int k = EnsureChunkFoliage(*c, id);
    const size_t n = c->foliage.size();
    for (size_t p = 0; p < c->heights.size(); ++p) c->density[p * n + static_cast<size_t>(k)] = v;
    TidyFoliage(*c);
    c->version = NextChunkVersion();
    slot = std::move(c);
}

void FillAll(TerrainData& t, int id, uint8_t v) {
    for (int cz = 0; cz < t.size.chunksZ; ++cz) {
        for (int cx = 0; cx < t.size.chunksX; ++cx) FillDensity(t, cx, cz, id, v);
    }
}

FoliageFile Grass(float spacing) {
    FoliageFile f;
    f.shape = FoliageShape::Grass;
    f.spacing = spacing;
    f.scaleMin = 0.5f;
    f.scaleMax = 1.5f;
    return f;
}

size_t PlantCount(const TerrainData& t) {
    size_t n = 0;
    for (const auto& c : t.chunks) n += c->plants.size();
    return n;
}

}  // namespace

RM_TEST(Foliage_FileRoundTripsAndKeepsUnknownKeys) {
    FoliageFile f;
    f.shape = FoliageShape::Grass;
    f.model.guid = "model-guid";
    f.spacing = 0.75f;
    f.collision = false;
    reflect::Unknowns u;
    std::string error;
    const std::string bytes = WriteFoliageFile(f);
    const auto back = ReadFoliageFile(bytes, &error, &u);
    CHECK(back && back->shape == FoliageShape::Grass && back->model.guid == "model-guid" && Close(back->spacing, 0.75f) && !back->collision);
    // 知らないキーは書き戻す・違う種類のファイルと新しい形式は読まない。
    const auto withExtra = ReadFoliageFile(R"({"kind": "rm_engine.foliage", "format": 1, "future": 7})", &error, &u);
    CHECK(withExtra && WriteFoliageFile(*withExtra, &u).find("future") != std::string::npos);
    CHECK(!ReadFoliageFile(R"({"kind": "rm_engine.terrain"})", &error));
    CHECK(!ReadFoliageFile(R"({"kind": "rm_engine.foliage", "format": 99})", &error) && !error.empty());
    CHECK(!ReadFoliageFile("not json", &error));
}

RM_TEST(Foliage_TerrainFileRoundTripsDensityAndPlants) {
    TerrainData t = FlatWithFoliage();
    FillDensity(t, 1, 0, 1, 200);
    auto& slot = t.chunks[2];
    auto c = std::make_shared<TerrainChunk>(*slot);
    c->plants.push_back({1, 10.5f, 70.25f, 1.5f, 1.25f});
    slot = std::move(c);
    std::string error;
    const auto file = ReadTerrainFile(WriteTerrainFile(EncodeTerrain(t)), &error);
    CHECK(file && file->foliage.size() == 1 && file->foliage[0].kind.guid == "grass-guid");
    const auto back = file ? DecodeTerrain(*file, &error) : std::nullopt;
    CHECK(back.has_value());
    if (!back) return;
    CHECK(back->foliage.size() == 1 && back->FoliageIndex(1) == 0 && back->FoliageIndex(2) == -1);
    CHECK(back->Chunk(1, 0).foliage == t.Chunk(1, 0).foliage && back->Chunk(1, 0).density == t.Chunk(1, 0).density);
    CHECK(back->Chunk(0, 0).foliage.empty() && back->Chunk(0, 1).plants.size() == 1 && back->Chunk(0, 1).plants[0] == t.Chunk(0, 1).plants[0]);
    // 濃さの数が合わない区画は読まない。
    TerrainFile broken = EncodeTerrain(t);
    broken.chunks[1].density = "AAAA";
    CHECK(!DecodeTerrain(broken, &error) && !error.empty());
}

RM_TEST(Foliage_PackedChunksAndBakedTerrainKeepTheFoliage) {
    TerrainData t = FlatWithFoliage();
    FillDensity(t, 0, 0, 1, 90);
    auto& slot = t.chunks[0];
    auto c = std::make_shared<TerrainChunk>(*slot);
    c->plants.push_back({1, 3.f, 4.f, 0.5f, 2.f});
    slot = std::move(c);
    const TerrainChunk& before = t.Chunk(0, 0);
    const auto back = UnpackChunk(PackChunk(before, t.size), t.size, 0, 0);
    CHECK(back && back->foliage == before.foliage && back->density == before.density && back->plants == before.plants && back->heights == before.heights);
    std::string error;
    const auto baked = ReadBakedTerrain(WriteBakedTerrain(t), &error);
    CHECK(baked && baked->foliage.size() == 1 && baked->foliage[0].kind.guid == "grass-guid");
    if (!baked) return;
    CHECK(baked->Chunk(0, 0).density == before.density && baked->Chunk(0, 0).plants == before.plants && baked->Chunk(1, 1).foliage.empty());
}

RM_TEST(Foliage_ScatterIsStableFollowsDensityAndStaysInTheChunk) {
    TerrainData t = FlatWithFoliage();
    const FoliageFile kind = Grass(1.f);
    // 濃さ 0: 生えない。
    CHECK(ScatterChunk(t, 0, 0, 1, kind).empty());
    FillAll(t, 1, 255);
    const auto full = ScatterChunk(t, 0, 0, 1, kind);
    CHECK(full.size() == 64u * 64u);  // 濃さ 255: 間隔 1 m のマスごとに 1 本 (区画は 64 m 四方)
    CHECK(full == ScatterChunk(t, 0, 0, 1, kind));  // 同じ入力で同じ場所・同じ順
    for (const PlantPlace& p : full) {
        CHECK(p.x >= 0 && p.x < 64.f && p.z >= 0 && p.z < 64.f);
        CHECK(Close(p.y, t.Point(0, 0)) && p.scale >= 0.5f && p.scale <= 1.5f && p.yaw >= 0 && p.yaw < 2 * std::numbers::pi_v<float>);
    }
    // 濃さ半分: およそ半分。部品の「草の濃さ」0.5 も同じ。
    FillAll(t, 1, 128);
    const size_t half = ScatterChunk(t, 0, 0, 1, kind).size();
    CHECK(half > 1700 && half < 2400);
    FillAll(t, 1, 255);
    const size_t amount = ScatterChunk(t, 0, 0, 1, kind, 0.5f).size();
    CHECK(amount > 1700 && amount < 2400);
    // 区画ごとに作っても、となりの区画と同じ草が 2 度出ない (区画の分け方によらない格子)。
    size_t all = 0;
    for (int cz = 0; cz < 2; ++cz) {
        for (int cx = 0; cx < 2; ++cx) all += ScatterChunk(t, cx, cz, 1, kind).size();
    }
    CHECK(all >= 128u * 128u && all <= 129u * 129u);
    // 知らない種類は生えない。
    CHECK(ScatterChunk(t, 0, 0, 7, kind).empty());
}

RM_TEST(Foliage_ScatterSkipsHolesAndAddsPlacedPlants) {
    TerrainData t = FlatWithFoliage();
    FillAll(t, 1, 255);
    auto& slot = t.chunks[0];
    auto c = std::make_shared<TerrainChunk>(*slot);
    c->holes.assign(c->heights.size(), 0);
    for (int j = 0; j < 32; ++j) {
        for (int i = 0; i < 32; ++i) c->holes[static_cast<size_t>(j * c->width + i)] = 1;  // 南西の 32 x 32 点
    }
    c->plants.push_back({1, 50.f, 50.f, 0.25f, 3.f});
    c->plants.push_back({1, 5.f, 5.f, 0.f, 1.f});  // (穴の中: 描かない)
    c->plants.push_back({2, 40.f, 40.f, 0.f, 1.f});  // (ほかの種類)
    slot = std::move(c);
    const auto places = ScatterChunk(t, 0, 0, 1, Grass(1.f));
    for (const PlantPlace& p : places) CHECK(HeightAt(t, p.x, p.z).has_value());
    CHECK(std::count_if(places.begin(), places.end(), [](const PlantPlace& p) { return p.x == 50.f && p.z == 50.f && p.scale == 3.f && p.yaw == 0.25f; }) == 1);
    CHECK(std::none_of(places.begin(), places.end(), [](const PlantPlace& p) { return p.x == 5.f && p.z == 5.f; }));
    CHECK(std::none_of(places.begin(), places.end(), [](const PlantPlace& p) { return p.x == 40.f && p.z == 40.f; }));
}

RM_TEST(Foliage_FarChunksDrawAPrefixAndPlantMatrixMatchesTheShader) {
    CHECK(FarCount(1000, 10.f, 80.f) == 1000 && FarCount(1000, 40.f, 80.f) == 1000);
    CHECK(FarCount(1000, 60.f, 80.f) == 500 && FarCount(1000, 80.f, 80.f) == 0 && FarCount(1000, 200.f, 80.f) == 0);
    CHECK(FarCount(1000, 70.f, 80.f) < FarCount(1000, 50.f, 80.f));
    CHECK(FarCount(10, 0.f, 0.f) == 0);
    // 行列: 大きさ・Y の回り (x' = cos x + sin z、z' = -sin x + cos z)・場所。
    const PlantPlace p{10.f, 2.f, -3.f, std::numbers::pi_v<float> / 2, 2.f};
    const Vec3 a = space3d::TransformPoint(PlantMatrix(p), {1.f, 1.f, 0.f});
    CHECK(Close(a.x, 10.f) && Close(a.y, 4.f) && Close(a.z, -5.f));
}

RM_TEST(Foliage_BrushPaintsAndErasesDensity) {
    TerrainData t = FlatWithFoliage();
    BrushSettings b;
    b.radius = 6.f;
    b.strength = 1.f;
    b.soft = 0.f;
    b.foliage = 1;
    const auto swaps = ApplyStamp(t, BrushTool::Foliage, b, false, {64.f, 64.f});  // 4 区画の角
    CHECK(swaps.size() == 4);
    CHECK(PointDensity(t, 1, 64, 64) == 255 && PointDensity(t, 1, 62, 66) == 255 && PointDensity(t, 1, 80, 64) == 0);
    CHECK(Close(DensityAt(t, 1, 64.f, 64.f), 1.f) && DensityAt(t, 1, 100.f, 100.f) == 0.f);
    // 弱い筆も、押し続ければ濃くなる (端数を持ち越す)。
    TerrainData w = FlatWithFoliage();
    BrushSettings weak = b;
    weak.strength = 0.001f;
    StampCarry carry;
    for (int i = 0; i < 20; ++i) ApplyStamp(w, BrushTool::Foliage, weak, false, {20.f, 20.f}, &carry);
    CHECK(PointDensity(w, 1, 20, 20) >= 4);
    // 反対で減らす: 0 になった種類は区画から外れる。無い種類は塗らない。
    ApplyStamp(t, BrushTool::Foliage, b, true, {64.f, 64.f});
    for (const auto& c : t.chunks) CHECK(c->foliage.empty() && c->density.empty());
    b.foliage = 9;
    CHECK(ApplyStamp(t, BrushTool::Foliage, b, false, {64.f, 64.f}).empty());
}

RM_TEST(Foliage_PlantBrushKeepsSpacingAndErases) {
    TerrainData t = FlatWithFoliage();
    BrushSettings b;
    b.radius = 10.f;
    b.foliage = 1;
    b.spacing = 3.f;
    b.scaleMin = 0.9f;
    b.scaleMax = 1.1f;
    for (int i = 0; i < 200; ++i) ApplyStamp(t, BrushTool::Plant, b, false, {30.f + static_cast<float>(i % 7) * 0.37f, 30.f + static_cast<float>(i / 7) * 0.29f});
    const size_t n = PlantCount(t);
    CHECK(n > 5 && n < 80);  // (筆の中に間隔 3 m で入る数より少ない)
    std::vector<Plant> all;
    for (const auto& c : t.chunks) {
        for (const Plant& p : c->plants) {
            all.push_back(p);
            CHECK(t.ChunkAt(p.x, p.z) == c->z * t.size.chunksX + c->x);  // その場所の区画が持つ
            CHECK(p.scale >= 0.9f && p.scale <= 1.1f && p.id == 1);
        }
    }
    for (size_t i = 0; i < all.size(); ++i) {
        for (size_t j = i + 1; j < all.size(); ++j) {
            const float dx = all[i].x - all[j].x, dz = all[i].z - all[j].z;
            CHECK(dx * dx + dz * dz >= 9.f - 1e-3f);
        }
    }
    // 反対: 筆の中のものを消す。
    b.radius = 30.f;
    ApplyStamp(t, BrushTool::Plant, b, true, {30.f, 30.f});
    CHECK(PlantCount(t) == 0);
}

RM_TEST(Foliage_RemoveKindAndGrowKeepTheRest) {
    TerrainData t = FlatWithFoliage();
    AssetRef tree;
    tree.guid = "tree-guid";
    const auto id = AddFoliage(t, tree);
    CHECK(id && *id == 2 && t.foliage.size() == 2);
    FillDensity(t, 0, 0, 1, 100);
    FillDensity(t, 0, 0, 2, 50);
    auto& slot = t.chunks[3];
    auto c = std::make_shared<TerrainChunk>(*slot);
    c->plants.push_back({2, 100.f, 100.f, 0.f, 1.f});
    c->plants.push_back({1, 101.f, 100.f, 0.f, 1.f});
    slot = std::move(c);
    // 区画を足す (西に 1 列): 濃さと 1 本ずつは同じ場所のまま。
    const auto g = GrowTerrain(t, 1, 0, 0, 0);
    CHECK(g && g->foliage.size() == 2);
    if (g) {
        CHECK(PointDensity(*g, 1, 64 + 10, 10) == 100 && PointDensity(*g, 2, 64 + 10, 10) == 50 && PointDensity(*g, 1, 10, 10) == 0);
        CHECK(PlantCount(*g) == 2 && g->Chunk(2, 1).plants.size() == 2 && Close(g->Chunk(2, 1).plants[0].x, 164.f));
    }
    // 種類を消す: その濃さと 1 本ずつが消え、ほかは残る。
    CHECK(RemoveFoliage(t, 2) && !RemoveFoliage(t, 2));
    CHECK(t.foliage.size() == 1 && PointDensity(t, 1, 10, 10) == 100 && PointDensity(t, 2, 10, 10) == 0);
    CHECK(t.Chunk(0, 0).foliage == std::vector<int>{1} && PlantCount(t) == 1);
    // 32 種類まで。
    for (int i = 0; i < 40; ++i) AddFoliage(t, tree);
    CHECK(t.foliage.size() == static_cast<size_t>(kMaxFoliage));
}

RM_TEST(Foliage_TreeCollisionIsOneCapsulePerTree) {
    TerrainData t = FlatWithFoliage();
    FillDensity(t, 0, 0, 1, 255);
    auto& slot = t.chunks[1];
    auto c = std::make_shared<TerrainChunk>(*slot);
    c->plants.push_back({1, 100.f, 20.f, 0.f, 2.f});
    slot = std::move(c);
    FoliageFile tree;
    tree.shape = FoliageShape::Tree;
    tree.spacing = 8.f;
    tree.trunkRadius = 0.5f;
    tree.trunkHeight = 4.f;
    std::vector<std::pair<int, FoliageFile>> kinds{{1, tree}};
    // 木: 生やした 1 本ごとにカプセル 1 つ。根元が地面 (高さ 2) で、上へ「幹の高さ x 大きさ」。
    const auto places = ScatterChunk(t, 0, 0, 1, tree);
    const auto g = terrain_x_physics::ChunkTrees(t, 0, 0, kinds);
    CHECK(!places.empty() && g.capsules.size() == places.size());
    bool fits = true;
    for (size_t i = 0; i < places.size() && i < g.capsules.size(); ++i) {
        const auto& p = places[i];
        const auto& k = g.capsules[i];
        const float r = 0.5f * p.scale, h = 4.f * p.scale;
        fits = fits && Close(k.radius, r) && Close(k.center.x, p.x) && Close(k.center.z, p.z) && Close(k.center.y - (k.halfHeight + r), p.y) &&
               Close(2.f * (k.halfHeight + r), h) && Close(p.y, 2.f, 0.01f);
    }
    CHECK(fits);
    // 1 本ずつ置いた木 (大きさ 2) も。
    const auto placed = terrain_x_physics::ChunkTrees(t, 1, 0, kinds);
    CHECK(placed.capsules.size() == 1 && !placed.capsules.empty() && Close(placed.capsules[0].radius, 1.f) && Close(placed.capsules[0].center.y, 2.f + 4.f, 0.01f));
    // 当たり無し・草: カプセルは無い。
    kinds[0].second.collision = false;
    CHECK(terrain_x_physics::ChunkTrees(t, 0, 0, kinds).capsules.empty());
    kinds[0].second.collision = true;
    kinds[0].second.shape = FoliageShape::Grass;
    CHECK(terrain_x_physics::ChunkTrees(t, 0, 0, kinds).Empty());
}
