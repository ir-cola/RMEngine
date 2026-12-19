// 地形の段階 6 (草木。docs/TERRAIN.md 5-3): 草木の種類のファイル (.rmfoliage の往復・知らないキー・違うファイル)・地形の
// ファイルとの往復 (濃さ・1 本ずつ・種類の並び)・Undo の詰め方 (PackChunk)・焼いた形 (FOLK・DENS・PLNT)・ばらまき方
// (同じ入力で同じ場所・濃さ 0 で 0 本・濃さに比例・区画の外に出ない・穴に生えない・区画の分け方によらない)・遠い区画の本数・
// 筆 (濃さを塗る・減らす・1 本ずつ置く・間隔・消す)・種類を消す・区画を足す・草の葉の束の形 (GrassTuftMesh) と葉の色の絵。

#include "Test.h"

#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"
#include "rm_engine/terrain/runtime/Brush.h"
#include "rm_engine/terrain/runtime/Foliage.h"
#include "rm_engine/terrain/runtime/TerrainBake.h"
#include "rm_engine/terrain/runtime/TerrainData.h"
#include "rm_engine/terrain_x_physics/runtime/TerrainShapes.h"

#include <algorithm>
#include <cmath>
#include <limits>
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
    // 草の作り方: 書いていない (前の版のファイル) は曲がった葉。板にしたものは板のまま往復する。
    const auto old = ReadFoliageFile(R"({"kind": "rm_engine.foliage", "format": 1, "shape": "Grass", "board": "b"})", &error);
    CHECK(old && old->grassMake == GrassMake::Blades && old->blades == FoliageFile{}.blades);
    FoliageFile boards;
    boards.shape = FoliageShape::Grass;
    boards.grassMake = GrassMake::Boards;
    boards.blades = 7;
    boards.bladeColor = {0.1f, 0.2f, 0.3f, 1};
    const auto boardsBack = ReadFoliageFile(WriteFoliageFile(boards), &error);
    CHECK(boardsBack && boardsBack->grassMake == GrassMake::Boards && boardsBack->blades == 7 && Close(boardsBack->bladeColor.g, 0.2f));
}

RM_TEST(Foliage_GrassTuftIsCurvedTaperedBlades) {
    constexpr int kBlades = 12, kSegments = 4;
    const space3d::MeshData m = GrassTuftMesh(0.9f, 0.6f, kBlades, kSegments);
    constexpr size_t kB = kBlades, kPerBlade = 2 * kSegments + 1;  // 段ごとに左右 2 点 + 先 1 点
    CHECK(m.vertices.size() == kB * kPerBlade && m.indices.size() == kB * (2 * kSegments - 1) * 3);
    CHECK(m.parts.size() == 1 && m.parts[0].indexCount == m.indices.size() && m.parts[0].material == 0);
    CHECK(Close(m.max.y, 0.6f) && Close(m.min.y, 0.f));  // 1 枚目の先が高さ・根元は地面
    CHECK(std::max({-m.min.x, m.max.x, -m.min.z, m.max.z}) <= 0.45f + 0.03f);  // 広がりの中 (+ 葉の幅)
    if (m.vertices.size() != kB * kPerBlade) return;
    for (const uint32_t i : m.indices) CHECK(i < m.vertices.size());
    Vec2 sum{0, 0};
    for (size_t b = 0; b < kB; ++b) {
        const space3d::MeshVertex* v = &m.vertices[b * kPerBlade];
        // 法線はいつも上向き (長さ 1)。uv: 根元 v = 1・先 v = 0、u は葉の色の列の真ん中 (葉の中で同じ)。
        for (size_t k = 0; k < kPerBlade; ++k) {
            CHECK(Close(space3d::Length(v[k].normal), 1.f) && v[k].normal.y > 0.5f);
            CHECK(Close(v[k].uv.x, v[0].uv.x) && v[k].uv.x > 0 && v[k].uv.x < 1);
        }
        CHECK(Close(v[0].uv.y, 1.f) && Close(v[kPerBlade - 1].uv.y, 0.f));
        // 根元が太く、上ほど細い (先は 1 点)。
        float lastWidth = 1e9f;
        for (size_t k = 0; k < static_cast<size_t>(kSegments); ++k) {
            const float w = space3d::Length(space3d::operator-(v[2 * k + 1].position, v[2 * k].position));
            CHECK(w < lastWidth && w > 0);
            lastWidth = w;
        }
        // 曲がっている: 下の段と上の段の向きが違い、先は根元より外にある。
        auto mid = [&](size_t k) { return space3d::operator*(space3d::operator+(v[2 * k].position, v[2 * k + 1].position), 0.5f); };
        const Vec3 tip = v[kPerBlade - 1].position;
        const Vec3 low = space3d::Normalize(space3d::operator-(mid(1), mid(0))), high = space3d::Normalize(space3d::operator-(tip, mid(kPerBlade / 2 - 1)));
        CHECK(space3d::Dot(low, high) < 0.999f && low.y > high.y);
        const Vec3 rootMid = mid(0);
        const Vec2 leanTo{tip.x - rootMid.x, tip.z - rootMid.z};
        const float leanLength = std::sqrt(leanTo.x * leanTo.x + leanTo.y * leanTo.y);
        CHECK(leanLength > 0.01f);
        if (leanLength > 0) sum = {sum.x + leanTo.x / leanLength, sum.y + leanTo.y / leanLength};
    }
    CHECK(std::sqrt(sum.x * sum.x + sum.y * sum.y) < 0.3f * static_cast<float>(kBlades));  // 葉は束のまわりのいろいろな向きへ傾く (片寄らない)
    // 同じ数ならいつも同じ形。段の数を変えても、葉の先は同じ所 (遠くの粗い束と並べても飛ばない)。
    const space3d::MeshData again = GrassTuftMesh(0.9f, 0.6f, kBlades, kSegments), coarse = GrassTuftMesh(0.9f, 0.6f, kBlades, 1);
    CHECK(again.vertices.size() == m.vertices.size() && again.indices == m.indices);
    for (size_t i = 0; i < std::min(again.vertices.size(), m.vertices.size()); ++i) CHECK(again.vertices[i].position == m.vertices[i].position);
    CHECK(coarse.vertices.size() == kB * 3 && coarse.indices.size() == kB * 3 && Close(coarse.max.y, m.max.y));
    for (size_t b = 0; b < kB && coarse.vertices.size() == kB * 3; ++b) {
        CHECK(space3d::Length(space3d::operator-(coarse.vertices[b * 3 + 2].position, m.vertices[b * kPerBlade + kPerBlade - 1].position)) < 1e-5f);
    }
    // 数がおかしい: 空。多すぎる葉と段は上限まで。
    CHECK(GrassTuftMesh(0.f, 0.6f, 4, 2).vertices.empty() && GrassTuftMesh(1.f, std::nanf(""), 4, 2).vertices.empty());
    CHECK(GrassTuftMesh(1.f, 1.f, 0, 2).vertices.empty() && GrassTuftMesh(1.f, 1.f, 4, 0).vertices.empty());
    CHECK(GrassTuftMesh(1.f, 1.f, 1000, 1000).vertices.size() == static_cast<size_t>(kMaxBlades) * (2 * kMaxBladeSegments + 1));
}

RM_TEST(Foliage_GrassTuftThicknessScalesOnlyTheBladeWidth) {
    constexpr int kBlades = 6, kSegments = 3;
    constexpr size_t kPerBlade = 2 * kSegments + 1;
    const space3d::MeshData one = GrassTuftMesh(0.9f, 0.6f, kBlades, kSegments), thin = GrassTuftMesh(0.9f, 0.6f, kBlades, kSegments, 0.4f);
    CHECK(one.vertices.size() == thin.vertices.size() && one.indices == thin.indices);
    if (one.vertices.size() != thin.vertices.size() || one.vertices.size() != kBlades * kPerBlade) return;
    auto mid = [](const space3d::MeshData& m, size_t i) { return space3d::operator*(space3d::operator+(m.vertices[i].position, m.vertices[i + 1].position), 0.5f); };
    auto width = [](const space3d::MeshData& m, size_t i) { return space3d::Length(space3d::operator-(m.vertices[i + 1].position, m.vertices[i].position)); };
    for (size_t b = 0; b < kBlades; ++b) {
        const size_t root = b * kPerBlade, tip = root + kPerBlade - 1;
        CHECK(Close(width(thin, root), 0.4f * width(one, root)));                                       // 幅だけ 0.4 倍
        CHECK(space3d::Length(space3d::operator-(mid(thin, root), mid(one, root))) < 1e-5f);              // 葉の真ん中の線と先は同じ
        CHECK(space3d::Length(space3d::operator-(thin.vertices[tip].position, one.vertices[tip].position)) < 1e-5f);
    }
    // 範囲の外は 0.1..3 に寄せる・数でない: 1。
    const space3d::MeshData nan = GrassTuftMesh(0.9f, 0.6f, kBlades, kSegments, std::nanf("")), tiny = GrassTuftMesh(0.9f, 0.6f, kBlades, kSegments, 0.f);
    CHECK(Close(width(nan, 0), width(one, 0)) && Close(width(tiny, 0), 0.1f * width(one, 0)));
}

RM_TEST(Foliage_GrassBladeColorsDarkAtTheFoot) {
    const std::vector<uint8_t> px = GrassBladePixels();
    CHECK(px.size() == static_cast<size_t>(kBladeTints) * kBladeRows * 4);
    if (px.size() != static_cast<size_t>(kBladeTints) * kBladeRows * 4) return;
    auto at = [&](int c, int r, int ch) { return static_cast<int>(px[(static_cast<size_t>(r) * kBladeTints + static_cast<size_t>(c)) * 4 + static_cast<size_t>(ch)]); };
    bool differ = false;
    for (int c = 0; c < kBladeTints; ++c) {
        for (int r = 0; r < kBladeRows; ++r) {
            CHECK(at(c, r, 3) == 255);
            if (r > 0) CHECK(at(c, r, 1) <= at(c, r - 1, 1));  // 下 (根元) ほど暗い
        }
        CHECK(at(c, kBladeRows - 1, 1) + 60 < at(c, 0, 1));
        if (c > 0 && at(c, 0, 1) != at(0, 0, 1)) differ = true;
    }
    CHECK(differ);  // 葉ごとに色合いが違う
}

// 1 本ずつの色のばらつき (PlantTint): 強さ 0 (と数でない) はいつも 1・同じ場所は同じ色・場所で違う・幅は強さに比例して
// 決まった範囲・黄色み (赤 >= 緑 >= 青 の向き)・範囲の外の強さは 1 に収める。種類のファイルの往復。
RM_TEST(Foliage_PlantTintVariesByPlaceAndZeroKeepsTheColor) {
    for (float x : {0.f, 1.5f, -3.25f, 100.f}) {
        const Vec3 c = PlantTint(x, x * 0.7f, 0.f);
        CHECK(c.x == 1 && c.y == 1 && c.z == 1);
        const Vec3 n = PlantTint(x, 2.f, std::numeric_limits<float>::quiet_NaN());
        CHECK(n.x == 1 && n.y == 1 && n.z == 1);
    }
    const Vec3 a = PlantTint(3.5f, 7.25f, 1.f), b = PlantTint(3.5f, 7.25f, 1.f);
    CHECK(a.x == b.x && a.y == b.y && a.z == b.z);
    CHECK(PlantTint(3.5f, 7.25f, 5.f).y == a.y);  // (1 に収める)
    bool differ = false;
    float lo = 10, hi = 0;
    for (int i = 0; i < 400; ++i) {
        const float x = static_cast<float>(i % 20) * 0.8f, z = static_cast<float>(i / 20) * 0.8f;
        const Vec3 c = PlantTint(x, z, 1.f);
        if (c.y != a.y) differ = true;
        lo = std::min(lo, c.y);
        hi = std::max(hi, c.y);
        CHECK(c.z <= c.y + 1e-6f && c.y <= c.x + 1e-6f);  // 黄色みは赤を上げ青を下げる
        CHECK(c.y >= (1 - kTintLight) * 0.99f && c.x <= (1 + kTintLight) * (1 + 0.5f * kTintWarm) + 1e-4f);
        CHECK(c.z >= (1 - kTintLight) * (1 - kTintWarm) - 1e-4f);
    }
    CHECK(differ);
    CHECK(hi - lo > kTintLight);  // 明るさが広くばらつく
    FoliageFile f;
    f.shape = FoliageShape::Grass;
    f.colorVariation = 0.35f;
    std::string err;
    const std::optional<FoliageFile> back = ReadFoliageFile(WriteFoliageFile(f), &err);
    CHECK(back.has_value() && Close(back->colorVariation, 0.35f));
    CHECK(FoliageFile{}.colorVariation == 0.f);  // 既定は今までと同じ色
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

RM_TEST(Foliage_ScatterAllowsLawnLikeSpacing) {
    // 芝生のような細かい間隔 (区画の 1 辺の 1/320) も、その間隔のまま生える (前は 1 辺 256 マスで頭打ち)。
    TerrainData t = FlatWithFoliage();
    FillAll(t, 1, 255);
    FoliageFile kind = Grass(1.f);
    kind.spacing = 0.2f;
    const size_t n = ScatterChunk(t, 0, 0, 1, kind).size();
    CHECK(n >= 319u * 319u && n <= 321u * 321u);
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

// FIX_LIST 5-f: 遠くの草の束は葉を減らし (一番近い段はそのまま)、そのぶん葉を太くする。三角形も同じだけ減る。
RM_TEST(Foliage_FewerBladesFarAway) {
    CHECK(GrassLodBlades(24, 0, GrassBladeCut::Some) == 24 && GrassLodBlades(24, 1, GrassBladeCut::Some) == 12 && GrassLodBlades(24, 2, GrassBladeCut::Some) == 6);
    CHECK(GrassLodBlades(24, 0, GrassBladeCut::More) == 24 && GrassLodBlades(24, 1, GrassBladeCut::More) == 6 && GrassLodBlades(24, 2, GrassBladeCut::More) == 3);
    CHECK(GrassLodBlades(24, 2, GrassBladeCut::None) == 24 && GrassLodBlades(24, 9, GrassBladeCut::Some) == 6);
    CHECK(GrassLodBlades(1, 2, GrassBladeCut::More) == 1 && GrassLodBlades(0, 0, GrassBladeCut::None) == 1 && GrassLodBlades(-3, 2, GrassBladeCut::Some) == 1);
    CHECK(GrassLodWiden(24, 6) == 2.f && GrassLodWiden(24, 24) == 1.f && GrassLodWiden(24, 0) == 1.f && GrassLodWiden(0, 6) == 1.f);
    const auto all = GrassTuftMesh(0.5f, 0.6f, 24, 2), fewer = GrassTuftMesh(0.5f, 0.6f, GrassLodBlades(24, 1, GrassBladeCut::Some), 2, GrassLodWiden(24, 12));
    CHECK(!all.indices.empty() && fewer.indices.size() * 2 == all.indices.size());
}

RM_TEST(Foliage_CoarseGrassKeepsTheSamePlantsAndWidensTheTuft) {
    CHECK(GrassThinLevel(10.f, 25.f) == 0 && GrassThinLevel(25.f, 25.f) == 1 && GrassThinLevel(49.f, 25.f) == 1 && GrassThinLevel(50.f, 25.f) == 2);
    CHECK(GrassThinLevel(1e9f, 25.f) == kMaxGrassThin && GrassThinLevel(100.f, 0.f) == 0 && GrassThinLevel(100.f, std::nanf("")) == 0);
    CHECK(ThinCount(1000, 0) == 1000 && ThinCount(1000, 1) == 250 && ThinCount(1001, 1) == 251 && ThinCount(1, 5) == 1 && ThinCount(0, 2) == 0);
    // 粗い段で作った場所 = 全部の並びの先頭 (およそ 1/4 ずつ)。
    TerrainData t = FlatWithFoliage();
    auto chunk = std::make_shared<TerrainChunk>(t.Chunk(0, 0));
    EnsureChunkFoliage(*chunk, 1);
    std::fill(chunk->density.begin(), chunk->density.end(), uint8_t{255});
    t.chunks[0] = chunk;
    FoliageFile kind;
    kind.spacing = 0.5f;
    const std::vector<PlantPlace> all = ScatterChunk(t, 0, 0, 1, kind);
    for (int thin = 1; thin <= 3; ++thin) {
        const std::vector<PlantPlace> few = ScatterChunk(t, 0, 0, 1, kind, 1.f, thin);
        const double want = static_cast<double>(all.size()) / std::pow(4.0, thin);
        CHECK(!few.empty() && few.size() < all.size() && std::fabs(static_cast<double>(few.size()) - want) < 0.25 * want + 8.0);
        CHECK(std::equal(few.begin(), few.end(), all.begin()));
    }
    // 粗い束: 葉の数と高さは同じ、葉の幅は 4^1.7 倍、根元は広く散る。
    const space3d::MeshData one = GrassTuftMesh(0.7f, 0.34f, 24, 1, 0.5f), wide = GrassTuftMesh(0.7f, 0.34f, 24, 1, 0.5f, 4.f);
    CHECK(one.vertices.size() == wide.vertices.size() && one.indices == wide.indices && Close(one.max.y, wide.max.y));
    auto width = [](const space3d::MeshData& m) { return space3d::Length(space3d::operator-(m.vertices[1].position, m.vertices[0].position)); };
    CHECK(Close(width(wide), std::pow(4.f, 1.7f) * width(one)) && wide.max.x > 2.f * one.max.x);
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
