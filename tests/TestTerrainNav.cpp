// 地形 × ナビ (docs/TERRAIN.md 5-7・段階 8): 地形の三角形 (穴を抜く・描く三角形と同じ分け方)・層のエリア・木の幹の柱・
// 指紋・部品「ナビメッシュ」の「地形を焼く」・焼いた道。段階 10 の残り (12 章): 区画の四角だけを焼く (まわりだけ集めても全部を
// 焼いたのと同じ)・ゲームの中でスクリプトが変えた地形の所だけを焼き直す (「ゲームの中で焼き直す」が切ってあっても)。

#include "Test.h"

#include "base/Json.h"
#include "base/Utf.h"
#include "base/Version.h"
#include "core/RuntimeRegistry.h"
#include "platform/Shell.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/SceneFile.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_navigation/runtime/Components.h"
#include "rm_engine/game_x_navigation/runtime/NavPorts.h"
#include "rm_engine/game_x_navigation/runtime/NavScene.h"
#include "rm_engine/game_x_navigation/runtime/NavWorld.h"
#include "rm_engine/game_x_terrain/runtime/TerrainGround.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"
#include "rm_engine/game_x_terrain/runtime/TerrainStore.h"
#include "rm_engine/navigation/runtime/Bake.h"
#include "rm_engine/navigation/runtime/NavFile.h"
#include "rm_engine/navigation_x_3d/runtime/Register.h"
#include "rm_engine/navigation_x_physics/runtime/Register.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/navigation/runtime/Query.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/terrain/runtime/Brush.h"
#include "rm_engine/terrain/runtime/ChunkMesh.h"
#include "rm_engine/terrain/runtime/Foliage.h"
#include "rm_engine/terrain/runtime/Splat.h"
#include "rm_engine/terrain/runtime/TerrainData.h"
#include "rm_engine/terrain/runtime/TerrainFile.h"
#include "rm_engine/terrain_x_navigation/runtime/Register.h"
#include "rm_engine/terrain_x_navigation/runtime/TerrainNav.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::terrain;
using game_production::Scene;
using game_x_terrain::Terrains;

namespace {

bool Close(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

// 1 区画 (64 m 四方・マス 1 m)。点 (px, pz) の高さを `height` で (ファイルと同じ 16 ビットに丸める)。
TerrainData Land(const std::function<float(int, int)>& height) {
    TerrainSize size;
    size.cell = 1.f;
    size.chunksX = size.chunksZ = 1;
    size.low = -20.f, size.high = 60.f;
    TerrainData t = NewTerrain(size, "土");
    auto c = std::make_shared<TerrainChunk>(*t.chunks[0]);
    for (int j = 0; j < c->depth; ++j) {
        for (int i = 0; i < c->width; ++i) c->heights[static_cast<size_t>(j * c->width + i)] = Dequantize(Quantize(height(i, j), size.low, size.high), size.low, size.high);
    }
    c->version = NextChunkVersion();
    t.chunks[0] = std::move(c);
    return t;
}

// 点 (px0..px1, pz0..pz1) を穴に。
void Punch(TerrainData& t, int px0, int pz0, int px1, int pz1) {
    auto c = std::make_shared<TerrainChunk>(*t.chunks[0]);
    if (c->holes.empty()) c->holes.assign(c->heights.size(), 0);
    for (int pz = pz0; pz <= pz1; ++pz) {
        for (int px = px0; px <= px1; ++px) c->holes[static_cast<size_t>(pz * c->width + px)] = 1;
    }
    c->version = NextChunkVersion();
    t.chunks[0] = std::move(c);
}

// 2 つ目の層「沼地」(エリアの名前 `area`) を、x < `edge` の点に全部塗る。
void PaintSwamp(TerrainData& t, int edge, const std::string& area) {
    const auto id = AddLayer(t, "沼地");
    if (!id) return;
    t.layers.back().area = area;
    auto c = std::make_shared<TerrainChunk>(*t.chunks[0]);
    c->layers = {t.layers[0].id, *id};
    c->weights.assign(c->heights.size() * 2, 0);
    for (int j = 0; j < c->depth; ++j) {
        for (int i = 0; i < c->width; ++i) c->weights[static_cast<size_t>((j * c->width + i) * 2 + (i < edge ? 1 : 0))] = 255;
    }
    c->version = NextChunkVersion();
    t.chunks[0] = std::move(c);
}

const navigation::NavBounds kAll{{-1000, -1000, -1000}, {1000, 1000, 1000}};

FoliageFile Tree(bool collision) {
    FoliageFile f;
    f.shape = FoliageShape::Tree;
    f.collision = collision;
    f.trunkRadius = 0.4f;
    f.trunkHeight = 5.f;
    f.sink = 0.f;
    return f;
}

template <class T>
T& AddTo(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return *static_cast<T*>(s.Find(id)->FindComponent(reflect::TypeOf<T>().name)->value.Get());
}

Scene NavTerrainScene() {
    Scene s;
    s.SetSettingTypes({&reflect::TypeOf<game_x_navigation::NavSettings>()});
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_terrain::TerrainRenderer>(),
                         &reflect::TypeOf<game_x_navigation::NavMeshVolume>()});
    return s;
}

// 地形を置き場に入れ (ファイルの形を通す)、それを指す部品「地形」を `origin` に置く。
int PlaceTerrain(Scene& s, const TerrainData& t, const std::string& guid, Vec3 origin) {
    std::string err;
    CHECK(Terrains().Adopt(AssetRef{guid}, WriteTerrainFile(EncodeTerrain(t)), &err));
    const int id = s.Create("地形");
    AddTo<space3d::Transform>(s, id).position = origin;
    AddTo<game_x_terrain::TerrainRenderer>(s, id).terrain = AssetRef{guid};
    return id;
}

std::vector<const game_x_navigation::NavSourceInfo*> SourcesOf(const RuntimeRegistry& reg) {
    std::vector<const game_x_navigation::NavSourceInfo*> out;
    for (const auto& c : reg.Contributions<game_x_navigation::NavSourceInfo>(game_x_navigation::kNavSourcePoint)) out.push_back(c.item);
    return out;
}

}  // namespace

// 三角形は描く三角形 (ChunkMesh の段 0) と同じ並び・同じ場所で、穴の三角形は無い。範囲の外のマスは入れない。
RM_TEST(TerrainNav_GroundIsTheDrawnTrianglesWithoutHoles) {
    TerrainData t = Land([](int px, int pz) { return 0.2f * static_cast<float>(px) + 0.1f * static_cast<float>(pz % 7); });
    Punch(t, 20, 20, 23, 25);
    const Vec3 origin{-10, 3, 5};
    game_x_navigation::NavShape shape;
    terrain_x_navigation::AddGround(t, origin, kAll, {}, shape);
    const space3d::MeshData mesh = ChunkMesh(t, 0, 0, 0, 0.f);
    CHECK(shape.indices.size() == mesh.indices.size() && shape.areas.size() * 3 == shape.indices.size());
    CHECK(shape.indices.size() < static_cast<size_t>(64 * 64 * 6));  // (穴の分だけ少ない)
    const Vec3 corner = ChunkCorner(t, 0, 0);
    bool same = shape.indices.size() == mesh.indices.size();
    for (size_t i = 0; same && i < mesh.indices.size(); ++i) {
        const Vec3 a = shape.points[shape.indices[i]], b = mesh.vertices[mesh.indices[i]].position;
        same = Close(a.x, origin.x + corner.x + b.x) && Close(a.y, origin.y + corner.y + b.y) && Close(a.z, origin.z + corner.z + b.z);
    }
    CHECK(same);
    // 表は上 (歩ける)。
    bool up = true;
    for (size_t i = 0; i + 2 < shape.indices.size(); i += 3) {
        const Vec3 a = shape.points[shape.indices[i]], b = shape.points[shape.indices[i + 1]], c = shape.points[shape.indices[i + 2]];
        const Vec3 e0{b.x - a.x, b.y - a.y, b.z - a.z}, e1{c.x - a.x, c.y - a.y, c.z - a.z};
        up = up && (e0.z * e1.x - e0.x * e1.z) > 0;
    }
    CHECK(up);
    // 範囲 (ワールドの x 0..4, z 10..12) に触れるマスだけ: x のマス 10..14、z のマス 5..7 (触れる境目のマスも)。
    game_x_navigation::NavShape part;
    terrain_x_navigation::AddGround(t, origin, {{0, -100, 10}, {4, 100, 12}}, {}, part);
    CHECK(part.indices.size() == static_cast<size_t>(4 * 2 * 6));
    // 高さが範囲の外のマスも入れない。
    game_x_navigation::NavShape high;
    terrain_x_navigation::AddGround(t, origin, {{-1000, 500, -1000}, {1000, 600, 1000}}, {}, high);
    CHECK(high.indices.empty());
}

// 層の「エリアの名前」がナビのエリアの種類の名前と同じなら、その番号。違う名前・空はふつう。マスの一番濃い層で決める。
RM_TEST(TerrainNav_LayerAreaNamesBecomeNavAreaCodes) {
    TerrainData t = Land([](int, int) { return 1.f; });
    PaintSwamp(t, 16, "沼");
    const std::vector<game_x_navigation::NavAreaKind> kinds = game_x_navigation::DefaultAreaKinds();  // ふつう 0・沼 1・立入禁止 2
    auto codes = terrain_x_navigation::LayerAreaCodes(t, kinds);
    CHECK(codes.size() == 2 && codes[0] == navigation::kAreaNormal && codes[1] == 1);
    t.layers[0].area = "立入禁止";
    t.layers[1].area = "溶岩";  // (種類に無い)
    codes = terrain_x_navigation::LayerAreaCodes(t, kinds);
    CHECK(codes.size() == 2 && codes[0] == 2 && codes[1] == navigation::kAreaNormal);
    t.layers[0].area = "";
    t.layers[1].area = "沼";
    codes = terrain_x_navigation::LayerAreaCodes(t, kinds);
    game_x_navigation::NavShape shape;
    terrain_x_navigation::AddGround(t, {0, 0, 0}, kAll, codes, shape);
    // x < 16 の点を塗った: マス 0..14 は全部沼 (4 つの角が沼)・マス 16.. はふつう。
    bool ok = shape.areas.size() == static_cast<size_t>(64 * 64 * 2);
    for (size_t k = 0; ok && k < shape.areas.size(); ++k) {
        const float x = shape.points[shape.indices[k * 3]].x;  // (三角形の 1 つ目の点はマスの角)
        if (x < 14.5f) ok = shape.areas[k] == 1;
        if (x > 15.5f) ok = shape.areas[k] == navigation::kAreaNormal;
    }
    CHECK(ok);
}

// 当たりのある木だけが、幹の柱 (歩けない) になる。場所と太さ・高さは物理のカプセルと同じ。範囲の外の木は入れない。
RM_TEST(TerrainNav_CollidingTreesBecomeTrunkPrisms) {
    TerrainData t = Land([](int, int) { return 2.f; });
    AddFoliage(t, AssetRef{"tree-guid"});
    auto c = std::make_shared<TerrainChunk>(*t.chunks[0]);
    c->plants.push_back({1, 20.f, 30.f, 0.f, 2.f});
    c->plants.push_back({1, 50.f, 10.f, 0.f, 1.f});
    c->version = NextChunkVersion();
    t.chunks[0] = std::move(c);
    const Vec3 origin{100, 0, 0};
    std::vector<std::pair<int, FoliageFile>> kinds{{1, Tree(true)}};
    game_x_navigation::NavShape shape;
    terrain_x_navigation::AddTrunks(t, origin, kAll, kinds, shape);
    constexpr size_t kPerTree = terrain_x_navigation::kTrunkSides * 3;  // 横 2 つとふた 1 つ
    CHECK(shape.indices.size() == 2 * kPerTree * 3 && shape.areas.size() == 2 * kPerTree);
    bool none = true;
    for (const uint8_t a : shape.areas) none = none && a == navigation::kAreaNone;
    CHECK(none);
    // 1 本目 (大きさ 2): 中心 (120, 30)・半径 0.8・地面 (2) の少し下から 2 + 10 まで (並びは乱数の順: 場所で選ぶ)。
    float r = 0, top = -1e9f, bottom = 1e9f;
    for (size_t i = 0; i < shape.indices.size(); ++i) {
        const Vec3 p = shape.points[shape.indices[i]];
        if (std::fabs(p.x - 120.f) > 5.f) continue;
        r = std::max(r, std::sqrt((p.x - 120.f) * (p.x - 120.f) + (p.z - 30.f) * (p.z - 30.f)));
        top = std::max(top, p.y), bottom = std::min(bottom, p.y);
    }
    CHECK(Close(r, 0.8f, 1e-3f) && Close(top, 12.f, 0.01f) && bottom < 2.f);
    // 範囲が 2 本目だけに触れる。
    game_x_navigation::NavShape one;
    terrain_x_navigation::AddTrunks(t, origin, {{148, -10, 8}, {152, 10, 12}}, kinds, one);
    CHECK(one.areas.size() == kPerTree);
    // 当たりの無い木・草は入れない。
    game_x_navigation::NavShape no;
    kinds[0].second.collision = false;
    terrain_x_navigation::AddTrunks(t, origin, kAll, kinds, no);
    kinds[0].second = Tree(true);
    kinds[0].second.shape = FoliageShape::Grass;
    terrain_x_navigation::AddTrunks(t, origin, kAll, kinds, no);
    CHECK(no.indices.empty());
}

// 区画の中身の印: 同じ中身なら版が違っても同じ。高さ・穴・層・草木を変えると違う。
RM_TEST(TerrainNav_ChunkContentHashIgnoresVersion) {
    TerrainData t = Land([](int px, int) { return 0.5f * static_cast<float>(px); });
    const uint64_t before = ChunkContentHash(*t.chunks[0]);
    auto copy = std::make_shared<TerrainChunk>(*t.chunks[0]);
    copy->version = NextChunkVersion();
    CHECK(ChunkContentHash(*copy) == before);
    copy->heights[100] += 0.25f;
    CHECK(ChunkContentHash(*copy) != before);
    copy = std::make_shared<TerrainChunk>(*t.chunks[0]);
    copy->holes.assign(copy->heights.size(), 0);
    CHECK(ChunkContentHash(*copy) != before);  // (穴の並びがある: 全部 0 でも別の中身)
    copy = std::make_shared<TerrainChunk>(*t.chunks[0]);
    copy->plants.push_back({1, 3.f, 4.f, 0.f, 1.f});
    CHECK(ChunkContentHash(*copy) != before);
}

// シーンから: 口 source の「地形」が三角形を出し (UI スレッドの写しでも、その場の写しでも同じ)、部品「ナビメッシュ」の
// 「地形を焼く」を切ると入らない。指紋は同じ中身で同じ・地形を変えると変わる。焼くと穴を回る道が見つかる。
RM_TEST(TerrainNav_SceneBakesTerrainAndFingerprintFollowsContent) {
    Terrains().Clear();
    RuntimeRegistry reg;
    terrain_x_navigation::RegisterRuntime(reg);
    const auto sources = SourcesOf(reg);
    CHECK(sources.size() == 1 && sources[0]->hold && std::string(sources[0]->id) == "terrain");
    if (sources.size() != 1) return;

    TerrainData t = Land([](int px, int pz) { return 0.05f * static_cast<float>(px) + 0.02f * static_cast<float>(pz); });
    Punch(t, 28, 22, 36, 42);  // 真ん中の穴 (落ちる所)
    PaintSwamp(t, 10, "沼");
    Scene s = NavTerrainScene();
    const int land = PlaceTerrain(s, t, "nav-terrain-guid", {-32, 0, -32});
    const int vol = s.Create("範囲");
    AddTo<space3d::Transform>(s, vol).position = {0, 2, 0};
    AddTo<game_x_navigation::NavMeshVolume>(s, vol).size = {44, 12, 44};
    (void)land;

    const game_x_navigation::Worlds worlds = game_x_navigation::WorldsOf(s);
    const auto v = game_x_navigation::FindVolume(s, worlds, vol);
    CHECK(v.has_value() && v->volume.terrain);
    if (!v) return;
    navigation::NavInput in;
    CHECK(game_x_navigation::CollectInput(s, worlds, *v, sources, nullptr, {}, in));
    CHECK(in.Triangles() > 1000);
    int swamp = 0;
    for (const uint8_t a : in.areas) swamp += a == 1 ? 1 : 0;
    CHECK(swamp > 0);
    // 写しを先に作って渡しても同じ (エディターは UI スレッドで写し、作業スレッドで集める)。
    const auto held = game_x_navigation::HoldSources(s, sources, nullptr);
    CHECK(held.size() == 1 && held[0] != nullptr);
    navigation::NavInput same;
    CHECK(game_x_navigation::CollectInput(s, worlds, *v, sources, nullptr, {}, same, held));
    CHECK(same.Triangles() == in.Triangles());
    // 「地形を焼く」を切る: 入らない。
    game_x_navigation::NavVolume off = *v;
    off.volume.terrain = false;
    navigation::NavInput none;
    CHECK(game_x_navigation::CollectInput(s, worlds, off, sources, nullptr, {}, none));
    CHECK(none.Triangles() == 0);

    // 指紋: 同じ中身を読み直しても同じ。高さを変えると変わる。「地形を焼く」を切っても変わる。
    const game_x_navigation::NavAgentType type;
    const uint64_t print = game_x_navigation::Fingerprint(s, worlds, *v, type, sources, nullptr);
    std::string err;
    CHECK(Terrains().Adopt(AssetRef{"nav-terrain-guid"}, WriteTerrainFile(EncodeTerrain(t)), &err));
    CHECK(game_x_navigation::Fingerprint(s, worlds, *v, type, sources, nullptr) == print);
    CHECK(game_x_navigation::Fingerprint(s, worlds, off, type, sources, nullptr) != print);
    TerrainData raised = t;
    auto c = std::make_shared<TerrainChunk>(*raised.chunks[0]);
    c->heights[2000] += 1.f;
    c->version = NextChunkVersion();
    raised.chunks[0] = std::move(c);
    CHECK(Terrains().Adopt(AssetRef{"nav-terrain-guid"}, WriteTerrainFile(EncodeTerrain(raised)), &err));
    CHECK(game_x_navigation::Fingerprint(s, worlds, *v, type, sources, nullptr) != print);
    CHECK(Terrains().Adopt(AssetRef{"nav-terrain-guid"}, WriteTerrainFile(EncodeTerrain(t)), &err));

    // 焼く: 穴の左から右へは、穴を回る道。
    navigation::BakeOptions o = game_x_navigation::BakeOptionsOf(*v, type);
    navigation::NavData d;
    CHECK(navigation::Bake(in, o, {}, nullptr, d, &err));
    navigation::NavMesh mesh;
    CHECK(mesh.Load(d, nullptr));
    auto ground = [](float x, float z) { return 0.05f * (x + 32.f) + 0.02f * (z + 32.f); };
    const Vec3 a{-12, ground(-12, 0), 0}, b{12, ground(12, 0), 0};
    const navigation::NavPath path = mesh.FindPath(a, b);
    CHECK(path.status == navigation::NavPath::Status::Found && path.points.size() >= 3);
    CHECK(path.length > 26.f);  // (まっすぐなら 24 m)
    Terrains().Clear();
}

// 区画の四角だけ (BakeOptions::only): 地形の一部を高くした後、その所に触れる区画の四角を、その四角のまわりだけ集めた三角形で
// 焼くと、全部を集めて全部を焼いたのと同じ物 (区画・指紋) になる。集めた三角形は全部より少ない。前の物と形が合わなければ焼かない。
RM_TEST(TerrainNav_OnlyTilesBakeLikeTheWhole) {
    Terrains().Clear();
    RuntimeRegistry reg;
    terrain_x_navigation::RegisterRuntime(reg);
    const auto sources = SourcesOf(reg);
    auto slope = [](int px, int pz) { return 0.03f * static_cast<float>(px) + 0.01f * static_cast<float>(pz); };
    const TerrainData before = Land(slope);
    Scene s = NavTerrainScene();
    PlaceTerrain(s, before, "nav-only-guid", {-32, 0, -32});
    const int vol = s.Create("範囲");
    AddTo<space3d::Transform>(s, vol).position = {0, 2, 0};
    AddTo<game_x_navigation::NavMeshVolume>(s, vol).size = {40, 12, 40};
    const game_x_navigation::Worlds worlds = game_x_navigation::WorldsOf(s);
    const auto v = game_x_navigation::FindVolume(s, worlds, vol);
    CHECK(v.has_value());
    if (!v) return;
    const game_x_navigation::NavAgentType type;
    const navigation::BakeOptions o = game_x_navigation::BakeOptionsOf(*v, type);
    std::string err;
    navigation::NavInput in0;
    navigation::NavData d0;
    CHECK(game_x_navigation::CollectInput(s, worlds, *v, sources, nullptr, {}, in0) && navigation::Bake(in0, o, {}, nullptr, d0, &err));
    // 点 (38..42, 26..30) を 3 m 高く (上がれない台)。
    const TerrainData after = Land([&](int px, int pz) { return slope(px, pz) + (px >= 38 && px <= 42 && pz >= 26 && pz <= 30 ? 3.f : 0.f); });
    CHECK(Terrains().Adopt(AssetRef{"nav-only-guid"}, WriteTerrainFile(EncodeTerrain(after)), &err));
    navigation::NavInput in1;
    navigation::NavData d1;
    CHECK(game_x_navigation::CollectInput(s, worlds, *v, sources, nullptr, {}, in1) && navigation::Bake(in1, o, {}, nullptr, d1, &err));
    const navigation::NavBounds box{{-32 + 37.f, -100, -32 + 25.f}, {-32 + 43.f, 100, -32 + 31.f}};
    const navigation::TileRect r = navigation::TilesTouching(d0, box);
    CHECK(!r.Empty() && (r.x1 - r.x0) * (r.z1 - r.z0) < d0.tilesX * d0.tilesZ);
    game_x_navigation::NavVolume part = *v;
    part.bounds = navigation::CollectBounds(d0, r);
    navigation::NavInput inPart;
    CHECK(game_x_navigation::CollectInput(s, worlds, part, sources, nullptr, {}, inPart));
    CHECK(inPart.Triangles() > 0 && inPart.Triangles() < in1.Triangles() / 2);
    navigation::BakeOptions po = o;
    po.only = r;
    po.previous = &d0;
    int baked = 0;
    po.bakedTiles = &baked;
    navigation::NavData dp;
    CHECK(navigation::Bake(inPart, po, {}, nullptr, dp, &err));
    CHECK(dp.prints == d1.prints && dp.tiles == d1.tiles && dp.prints != d0.prints);
    CHECK(baked > 0 && baked <= (r.x1 - r.x0) * (r.z1 - r.z0));
    // 範囲の端の区画 (範囲より外にはみ出す): 集める所は範囲で切るので、変えていない所は前と同じ。
    const navigation::TileRect edge = navigation::TilesTouching(d0, {{15, -100, 15}, {25, 100, 25}});
    CHECK(!edge.Empty() && edge.x1 == d0.tilesX && edge.z1 == d0.tilesZ);
    part.bounds = navigation::CollectBounds(d0, edge);
    CHECK(part.bounds.max.x == v->bounds.max.x && part.bounds.max.z == v->bounds.max.z);
    navigation::NavInput inEdge;
    CHECK(game_x_navigation::CollectInput(s, worlds, part, sources, nullptr, {}, inEdge));
    po.only = edge;
    navigation::NavData de;
    CHECK(navigation::Bake(inEdge, po, {}, nullptr, de, &err));
    CHECK(de.prints == d0.prints && de.tiles == d0.tiles);
    po.only = r;
    // 前の物と形が合わない (体の形が違う): 焼かない。前の物が無い: 焼かない。
    navigation::NavData other = d0;
    other.agent.radius += 0.1f;
    po.previous = &other;
    navigation::NavData none;
    CHECK(!navigation::Bake(inPart, po, {}, nullptr, none, &err) && !err.empty());
    po.previous = nullptr;
    CHECK(!navigation::Bake(inPart, po, {}, nullptr, none, &err));
    // 触れない箱: 空の四角。
    CHECK(navigation::TilesTouching(d0, {{500, 0, 500}, {600, 1, 600}}).Empty());
    Terrains().Clear();
}

// ゲームの中: 焼いた物 (.rmnav) を読み、スクリプトが地形を上げる (rm::Terrain::Raise と同じ ShapeTerrainAt) と、「ゲームの中で
// 焼き直す」が切ってあっても、その所の区画だけを裏で焼き直して差し替える (区画の指紋が変わるのは四角の中だけ)。台の上は
// 歩けなくなり、台をまたぐ道は回り道になる。地形の口 changes は、初めは覚えるだけ・変えた区画の箱・大きさが変わると true。
RM_TEST(TerrainNav_GameRebakesOnlyAroundAScriptEdit) {
    Terrains().Clear();
    RuntimeRegistry reg;
    terrain_x_navigation::RegisterRuntime(reg);
    const auto sources = SourcesOf(reg);
    const TerrainData flat = Land([](int, int) { return 0.f; });
    Scene s = NavTerrainScene();
    const int land = PlaceTerrain(s, flat, "nav-game-guid", {-32, 0, -32});
    const int vol = s.Create("範囲");
    AddTo<space3d::Transform>(s, vol).position = {0, 2, 0};
    auto& volume = AddTo<game_x_navigation::NavMeshVolume>(s, vol);
    volume.size = {40, 12, 40};
    volume.baked = AssetRef{"000000000000000000000000000000f7"};
    CHECK(!volume.runtimeBake);
    std::string baked, err;
    {
        const game_x_navigation::Worlds worlds = game_x_navigation::WorldsOf(s);
        const auto v = game_x_navigation::FindVolume(s, worlds, vol);
        navigation::NavInput in;
        navigation::NavData d;
        const game_x_navigation::NavAgentType type = s.Setting<game_x_navigation::NavSettings>()->agentTypes.front();
        CHECK(v && game_x_navigation::CollectInput(s, worlds, *v, sources, nullptr, {}, in));
        CHECK(v && navigation::Bake(in, game_x_navigation::BakeOptionsOf(*v, type), {}, nullptr, d, &err));
        navigation::NavFileHead head;
        head.agentType = type.id;
        baked = navigation::WriteNavFile(d, head);
    }
    game_production::AssetAccess assets;
    assets.bytes = [&baked](const AssetRef& r) -> std::optional<std::string> {
        if (r.guid == "000000000000000000000000000000f7") return baked;
        return std::nullopt;
    };
    auto step = [&](int n) {
        for (int i = 0; i < n; ++i) {
            game_production::SystemContext ctx{s, 1.f / 60};
            ctx.assets = &assets;
            ctx.registry = &reg;
            game_x_navigation::RunNavigation(ctx);
        }
    };
    step(1);
    game_x_navigation::NavWorld& w = game_x_navigation::NavWorldOf(s);
    CHECK(w.Meshes().size() == 1 && !w.Meshes()[0].mesh->Empty());
    if (w.Meshes().size() != 1) return;
    const auto first = w.Meshes()[0].data;
    const Vec3 a{-12, 0, 0}, b{12, 0, 0};
    const navigation::NavPath straight = w.Meshes()[0].mesh->FindPath(a, b);
    CHECK(straight.status == navigation::NavPath::Status::Found && straight.length < 24.5f);
    CHECK(!w.Rebaking());

    // 真ん中を 6 m 上げる (半径 4 m の筆を何回か): 急な山。
    const game_x_terrain::TerrainStore::Reader read = game_x_terrain::ReaderOf(&assets);
    for (int i = 0; i < 40; ++i) CHECK(game_x_terrain::ShapeTerrainAt(s, read, BrushTool::Raise, {0, 0, 0}, 4.f, 1.f, 0.f, false));
    const game_x_terrain::StoredTerrain* stored = Terrains().Loaded(AssetRef{"nav-game-guid"});
    CHECK(stored && stored->edits == 40 && stored->editedAt.size() == 1 && stored->editedAt[0] == 40);
    bool rebaked = false;
    for (int i = 0; i < 600 && !rebaked; ++i) {
        step(1);
        w.WaitForRebakes();
        rebaked = w.Meshes()[0].data != first && !w.Rebaking();
    }
    step(1);
    CHECK(rebaked);
    const auto& now = w.Meshes()[0];
    CHECK(now.data->prints.size() == first->prints.size());
    int changed = 0;
    int x0 = 1 << 30, x1 = -1, z0 = 1 << 30, z1 = -1;
    for (size_t i = 0; i < first->prints.size(); ++i) {
        if (now.data->prints[i] == first->prints[i]) continue;
        ++changed;
        const int tx = static_cast<int>(i) % first->tilesX, tz = static_cast<int>(i) / first->tilesX;
        x0 = std::min(x0, tx), x1 = std::max(x1, tx), z0 = std::min(z0, tz), z1 = std::max(z1, tz);
    }
    CHECK(changed > 0 && changed < first->tilesX * first->tilesZ);
    const navigation::TileRect around = navigation::TilesTouching(*first, {{-6, -10, -6}, {6, 10, 6}});
    CHECK(x0 >= around.x0 && x1 < around.x1 && z0 >= around.z0 && z1 < around.z1);
    const navigation::NavPath detour = now.mesh->FindPath(a, b);
    CHECK(detour.status == navigation::NavPath::Status::Found && detour.length > straight.length + 0.5f);

    // 地形の口 changes: 初めは覚えるだけ。変えた区画の箱。地形を動かす: 箱で言えない (true)。
    const game_x_navigation::NavSourceInfo* terrainSource = sources.front();
    std::shared_ptr<void> state;
    std::vector<navigation::NavBounds> boxes;
    CHECK(terrainSource->changes && !terrainSource->changes(s, &assets, state, boxes) && boxes.empty());
    CHECK(game_x_terrain::ShapeTerrainAt(s, read, BrushTool::Lower, {10, 0, 10}, 2.f, 1.f, 0.f, false));
    CHECK(!terrainSource->changes(s, &assets, state, boxes) && boxes.size() == 1);
    CHECK(!boxes.empty() && boxes[0].min.x <= -32.f && boxes[0].max.x >= 32.f);
    boxes.clear();
    CHECK(!terrainSource->changes(s, &assets, state, boxes) && boxes.empty());
    static_cast<space3d::Transform*>(s.Find(land)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get())->position = {-30, 0, -32};
    CHECK(terrainSource->changes(s, &assets, state, boxes));
    Terrains().Clear();
}

// 見本「地形の見本」の焼いた物は、そのシーンと地形のものか (シーン・地形・木の種類を変えたら焼き直す)。
// 焼き直すとき: 環境変数 RM_REBAKE_TERRAIN_NAV_TEMPLATE=1 で RMTests.exe を走らせる (ファイルを書き直す)。
RM_TEST(TerrainNav_TemplateIsBaked) {
    const std::filesystem::path root = rmtest::RepoRoot() / L"plugins" / L"rm_engine" / L"game_x_terrain" / L"templates" / L"terrain_3d" / L"Assets";
    std::string why;
    // アセットの id -> ファイル (.meta から)。
    std::map<std::string, std::filesystem::path> files;
    for (const auto& f : std::filesystem::recursive_directory_iterator(root)) {
        if (f.path().extension() != L".meta") continue;
        const auto text = platform::ReadFileBytes(f.path(), &why);
        const auto doc = text ? json::Parse(*text) : std::nullopt;
        if (doc && doc->Find("guid")) files[doc->Find("guid")->AsString()] = std::filesystem::path(f.path()).replace_extension();
    }
    game_production::AssetAccess assets;
    assets.file = [&files](const AssetRef& ref) {
        const auto it = files.find(ref.guid);
        return it != files.end() ? it->second : std::filesystem::path{};
    };
    const auto text = platform::ReadFileBytes(root / L"Scenes" / L"Main.rmscene", &why);
    CHECK(text.has_value());
    if (!text) return;
    const auto doc = game_production::ReadSceneFile(*text, &why);
    CHECK(doc.has_value());
    if (!doc) return;
    Scene s;
    s.SetSettingTypes({&reflect::TypeOf<game_x_navigation::NavSettings>()});
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::MeshRenderer>(), &reflect::TypeOf<game_x_terrain::TerrainRenderer>(),
                         &reflect::TypeOf<game_x_navigation::NavMeshVolume>(), &reflect::TypeOf<game_x_navigation::NavAgent>(),
                         &reflect::TypeOf<game_x_navigation::NavGeometry>(), &reflect::TypeOf<physics::Rigidbody>(), &reflect::TypeOf<physics::Collider>(),
                         &reflect::TypeOf<physics::Character>()});
    s.Load(*doc);
    Terrains().Clear();
    RuntimeRegistry reg;
    navigation_x_3d::RegisterRuntime(reg);
    navigation_x_physics::RegisterRuntime(reg);
    terrain_x_navigation::RegisterRuntime(reg);
    const auto sources = SourcesOf(reg);
    const game_x_navigation::Worlds worlds = game_x_navigation::WorldsOf(s);
    const auto vols = game_x_navigation::Volumes(s, worlds);
    CHECK(vols.size() == 1);
    if (vols.size() != 1) return;
    const game_x_navigation::NavAgentType& type = *game_x_navigation::FindAgentType(*s.Setting<game_x_navigation::NavSettings>(), vols[0].volume.agentType);
    const std::string print = navigation::FingerprintText(game_x_navigation::Fingerprint(s, worlds, vols[0], type, sources, &assets));
    const std::filesystem::path file = root / L"Navigation" / PathFromUtf8("ナビの範囲.rmnav");
    navigation::NavInput in;
    CHECK(game_x_navigation::CollectInput(s, worlds, vols[0], sources, &assets, {}, in));
    // 地形の三角形 (60 m 四方・マス 2 m: 約 31 x 31 マス) と、範囲の中の 1 本ずつ置いた木 3 本の幹 (歩けない) が入る。
    size_t trunks = 0;
    for (const uint8_t a : in.areas) trunks += a == navigation::kAreaNone ? 1 : 0;
    CHECK(in.Triangles() > 1800 && trunks >= 3 * terrain_x_navigation::kTrunkSides * 3);
    char* rebake = nullptr;
    size_t len = 0;
    if (_dupenv_s(&rebake, &len, "RM_REBAKE_TERRAIN_NAV_TEMPLATE") == 0 && rebake) {
        free(rebake);
        navigation::BakeOptions o = game_x_navigation::BakeOptionsOf(vols[0], type);
        navigation::NavData d;
        CHECK(navigation::Bake(in, o, {}, nullptr, d, nullptr));
        navigation::NavFileHead h;
        h.engine = kEngineVersion;
        h.agentType = type.id;
        h.agentName = type.name;
        h.fingerprint = print;
        CHECK(platform::WriteFileAtomic(file, navigation::WriteNavFile(d, h), &why));
    }
    const auto bytes = platform::ReadFileBytes(file, &why);
    CHECK(bytes.has_value());
    if (bytes) {
        navigation::NavFileHead head;
        const auto data = navigation::ReadNavFile(*bytes, &head, &why);
        CHECK(data.has_value() && !data->tiles.empty());
        CHECK(head.fingerprint == print);  // 違う: 見本のシーンか地形が変わった。RM_REBAKE_TERRAIN_NAV_TEMPLATE=1 で焼き直す
        // 敵の所から、キャラクターの所まで道がある。
        navigation::NavMesh mesh;
        CHECK(data && mesh.Load(*data, nullptr));
        const auto path = mesh.FindPath({20, 3, -35}, {0, 0, -55});
        CHECK(path.status == navigation::NavPath::Status::Found);
    }
    CHECK(vols[0].volume.baked.guid == "5d1c7a9e3b2f4c6e8a0b1c2d3e4f5a66");
    Terrains().Clear();
}
