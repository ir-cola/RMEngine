// ナビゲーション 段階 5 (2D): マス目の道 (4 / 8 / 16 方向・角を切らない・費用・予約)・2D の焼き方 (壁の多角形・
// コライダー 2D・タイルマップ)・2D の動く者・マス目の動く者・スクリプトの版 3。設計 docs/NAVIGATION.md 16 章。

#include "Test.h"

#include "base/Version.h"
#include "core/RuntimeRegistry.h"
#include "platform/Shell.h"
#include "rm_engine/game_production/runtime/SceneFile.h"
#include "core/paint/Runs.h"
#include "core/reflect/Data.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_navigation/runtime/NavScene.h"
#include "rm_engine/game_x_navigation/runtime/NavWorld.h"
#include "rm_engine/game_x_navigation/runtime/Register.h"
#include "rm_engine/game_x_navigation/runtime/ScriptNav.h"
#include "rm_engine/game_x_navigation/runtime/sdk/RMNavAbi.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/navigation/runtime/Bake.h"
#include "rm_engine/navigation/runtime/GridPath.h"
#include "rm_engine/navigation/runtime/NavFile.h"
#include "rm_engine/navigation/runtime/Query.h"
#include "rm_engine/navigation_x_physics/runtime/Register.h"
#include "rm_engine/path_x_2d/runtime/Register.h"
#include "rm_engine/path_x_navigation/runtime/Register.h"
#include "rm_engine/paths/runtime/PathComponents.h"
#include "rm_engine/paths/runtime/PathWorld.h"
#include "rm_engine/paths/runtime/Register.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/tilemap/runtime/Tileset.h"
#include "rm_engine/tilemap_x_navigation/runtime/Register.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <set>
#include <string>

using namespace rm;
using namespace rm::navigation;
using game_production::Scene;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

// 文字の地図 (上の行から)。'#' 壁、'5' 費用 5、ほかは費用 1。左下が (0, 0)。
struct TextGrid {
    std::vector<std::string> rows;
    GridQuery Query(int directions) const {
        GridQuery q;
        q.cost = [this](GridCell c) {
            const char ch = rows[rows.size() - 1 - static_cast<size_t>(c.y)][static_cast<size_t>(c.x)];
            return ch == '#' ? 0.f : ch == '5' ? 5.f : 1.f;
        };
        q.directions = directions == 16 ? GridDirections::Sixteen : directions == 8 ? GridDirections::Eight : GridDirections::Four;
        q.min = {0, 0};
        q.max = {static_cast<int>(rows.front().size()) - 1, static_cast<int>(rows.size()) - 1};
        return q;
    }
};

// 1 歩ごとに、通るマスが全部通れる (角を切っていない)。
bool StepsClear(const std::vector<GridCell>& path, const GridQuery& q) {
    for (size_t i = 1; i < path.size(); ++i) {
        for (const GridCell c : GridLineCells(path[i - 1], path[i])) {
            if (q.cost(c) <= 0) return false;
        }
    }
    return true;
}

}  // namespace

RM_TEST(GridPathGoesStraightAndAroundWalls) {
    const TextGrid open{{".....", ".....", "....."}};
    const std::vector<GridCell> straight = FindGridPath({0, 1}, {4, 1}, open.Query(4));
    CHECK(straight.size() == 5);
    const TextGrid wall{{".....", "..#..", "..#..", "..#.."}};
    for (const int d : {4, 8, 16}) {
        const GridQuery q = wall.Query(d);
        const std::vector<GridCell> path = FindGridPath({0, 0}, {4, 0}, q);
        CHECK((!path.empty() && path.front() == GridCell{0, 0} && path.back() == GridCell{4, 0}));
        CHECK(StepsClear(path, q));
        CHECK((path == FindGridPath({0, 0}, {4, 0}, q)));  // (いつも同じ道)
    }
    const TextGrid closed{{"..#..", "..#..", "..#.."}};
    CHECK((FindGridPath({0, 0}, {4, 0}, closed.Query(8)).empty()));
    CHECK((FindGridPath({0, 0}, {2, 0}, closed.Query(8)).empty()));  // (壁の上は行き先にできない)
}

RM_TEST(GridPathNeverCutsCorners) {
    const TextGrid g{{"..", "#."}};  // (0,0) が壁
    CHECK((FindGridPath({1, 0}, {0, 1}, g.Query(8)).size() == 3));  // 斜めは壁の角: 回る
    const TextGrid open{{"..", ".."}};
    CHECK((FindGridPath({1, 0}, {0, 1}, open.Query(8)).size() == 2));  // 斜めに 1 歩
}

RM_TEST(GridPathSixteenDirectionsTakesKnightSteps) {
    const TextGrid open{{"...", "...", "..."}};
    const std::vector<GridCell> p = FindGridPath({0, 0}, {2, 1}, open.Query(16));
    CHECK(p.size() == 2);  // 桂馬の 1 歩
    CHECK((FindGridPath({0, 0}, {2, 1}, open.Query(8)).size() == 3));
    const TextGrid blocked{{"...", ".#.", "..."}};  // 真ん中の壁: 線が通るので桂馬で跳び越さない
    const GridQuery q = blocked.Query(16);
    const std::vector<GridCell> around = FindGridPath({0, 0}, {1, 2}, q);
    CHECK(around.size() > 2 && StepsClear(around, q));
    CHECK((GridLineCells({0, 0}, {2, 1}).size() == 4));
}

RM_TEST(GridPathPrefersCheapCells) {
    const TextGrid swamp{{".....", ".555.", "....."}};
    const std::vector<GridCell> p = FindGridPath({0, 1}, {4, 1}, swamp.Query(4));
    bool throughSwamp = false;
    for (const GridCell c : p) throughSwamp = throughSwamp || (c.y == 1 && c.x >= 1 && c.x <= 3);
    CHECK(!p.empty() && !throughSwamp);
    // ならし: 開けた所は始めと終わりだけ。費用の高いマスは飛ばさない。
    const TextGrid open{{".....", ".....", "....."}};
    CHECK((SmoothGridPath(FindGridPath({0, 0}, {4, 2}, open.Query(8)), open.Query(8)).size() == 2));
    CHECK(SmoothGridPath(p, swamp.Query(4)).size() > 2);
}

RM_TEST(GridReservationsKeepOthersOut) {
    GridReservations r;
    CHECK((r.Reserve({{0, 0}}, 1)));
    CHECK((!r.Reserve({{1, 0}, {0, 0}}, 2)));  // 全部取れなければ何も取らない
    CHECK((r.Owner({1, 0}) == 0 && r.Owner({0, 0}) == 1));
    CHECK((r.Reserve({{1, 0}, {0, 0}}, 1)));  // 自分の物はそのまま
    r.Release({0, 0}, 2);
    CHECK((r.Owner({0, 0}) == 1));
    r.ReleaseAll(1);
    CHECK((r.Owner({1, 0}) == 0 && r.Reserve({{0, 0}}, 2)));
}

RM_TEST(Nav2DWallsKeepTheRadius) {
    NavInput in;
    in.AddTriangle({-5, 0, -5}, {-5, 0, 5}, {5, 0, 5}, kAreaNormal);
    in.AddTriangle({-5, 0, -5}, {5, 0, 5}, {5, 0, -5}, kAreaNormal);
    NavAreaVolume wall;  // 真ん中の壁 (z -5 .. 3)
    wall.outline = {{-0.5f, -6}, {0.5f, -6}, {0.5f, 3}, {-0.5f, 3}};
    wall.minY = -1, wall.maxY = 1, wall.area = kAreaNone;
    in.walls.push_back(wall);
    BakeOptions o;
    o.bounds = {{-5, -1, -5}, {5, 2, 5}};
    o.agent.cellSize = 0.1f;
    o.agent.cellHeight = 0.05f;
    o.agent.radius = 0.3f;
    NavData d;
    CHECK((Bake(in, o, {}, nullptr, d, nullptr)));
    NavMesh mesh;
    CHECK(mesh.Load(d, nullptr));
    const NavPath path = mesh.FindPath({-3, 0, -3}, {3, 0, -3});
    CHECK(path.status == NavPath::Status::Found && path.length > 12.f);  // 壁の上を回る
    float closest = 100;
    for (const Vec3& p : path.points) {
        if (p.z < 3.f) closest = std::min(closest, std::fabs(p.x) - 0.5f);
        CHECK(std::fabs(p.y) < 0.2f);
    }
    CHECK(closest > 0.2f);
}

// --- シーンから (2D) -----------------------------------------------------------------------------
namespace {

using namespace rm::game_x_navigation;

constexpr char kSet[] = "000000000000000000000000000000e1";
constexpr char kBaked[] = "000000000000000000000000000000e2";

template <class T>
T& AddTo(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return *static_cast<T*>(s.Find(id)->FindComponent(reflect::TypeOf<T>().name)->value.Get());
}
template <class T>
T& Get(Scene& s, int id) {
    return *static_cast<T*>(s.Find(id)->FindComponent(reflect::TypeOf<T>().name)->value.Get());
}

Scene Flat() {
    Scene s;
    s.SetSettingTypes({&reflect::TypeOf<NavSettings>()});
    s.SetComponentTypes({&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<NavMeshVolume2D>(), &reflect::TypeOf<NavArea>(),
                         &reflect::TypeOf<NavGeometry>(), &reflect::TypeOf<game_x_navigation::NavAgent>(), &reflect::TypeOf<NavGridAgent>(), &reflect::TypeOf<physics::Collider2D>(),
                         &reflect::TypeOf<physics::Rigidbody>(), &reflect::TypeOf<game_x_tilemap::TileGrid>(), &reflect::TypeOf<game_x_tilemap::TileLayer>(),
                         &reflect::TypeOf<NavLink>(), &reflect::TypeOf<NavObstacle>(),
                         &reflect::TypeOf<NavSideVolume>(), &reflect::TypeOf<NavSideAgent>()});
    return s;
}

int Put(Scene& s, const char* name, Vec2 at) {
    const int id = s.Create(name);
    AddTo<space2d::Transform2D>(s, id).position = at;
    return id;
}

// タイル: 0 列 = 床、1 列 = 壁 (当たり全部)、2 列 = 沼 (移動コスト 8)、3 列 = タグ「通れない」(当たりなし)。
std::string Tileset() {
    tilemap::Tileset t;
    t.sources.push_back({});
    t.fields.push_back({"移動コスト", tilemap::TileFieldKind::Number, "1"});
    auto tile = [&](int column) -> tilemap::TileInfo& {
        tilemap::TileInfo i;
        i.source = 1, i.column = column;
        t.tiles.push_back(i);
        return t.tiles.back();
    };
    tile(1).shape = tilemap::TileShape::Full;
    tile(2).data.push_back({"移動コスト", "8"});
    tile(3).tags.push_back("通れない");
    tilemap::TileInfo& oneWay = tile(4);  // 4 列 = すり抜け床
    oneWay.shape = tilemap::TileShape::Full;
    oneWay.oneWay = true;
    tile(5).tags.push_back("はしご");  // 5 列 = はしご (当たりなし)
    return tilemap::WriteTileset(t);
}

// 幅 16 x 高さ 10 の地図 (文字は上の行から)。
const char* const kMap[10] = {
    "................",  //
    "................",  //
    "........#.......",  //
    "........#.......",  //
    "........#.......",  //
    "........#.......",  //
    "........#.......",  //
    "........#.......",  //
    "........#..xxx..",  //
    "........#.......",  //
};

int PutMap(Scene& s) {
    const int grid = Put(s, "タイルマップ", {0, 0});
    AddTo<game_x_tilemap::TileGrid>(s, grid);
    const int layer = s.Create("地面", grid, Scene::kEnd);
    AddTo<space2d::Transform2D>(s, layer);
    game_x_tilemap::TileLayer& l = AddTo<game_x_tilemap::TileLayer>(s, layer);
    l.tileset = AssetRef{kSet};
    std::vector<uint32_t> cells(tilemap::kChunkCells, 0);
    for (int y = 0; y < 10; ++y) {
        for (int x = 0; x < 16; ++x) {
            const char ch = kMap[9 - y][x];
            const int column = ch == '#' ? 1 : ch == 'x' ? 3 : ch == '~' ? 2 : 0;
            cells[static_cast<size_t>(y * tilemap::kChunkSize + x)] = tilemap::MakeTile(1, column, 0);
        }
    }
    l.chunks.push_back({0, 0, paint::EncodeRuns(std::span<const uint32_t>(cells))});
    return layer;
}

game_production::AssetAccess Assets(std::string* baked) {
    game_production::AssetAccess a;
    a.bytes = [baked](const AssetRef& r) -> std::optional<std::string> {
        if (r.guid == kSet) return Tileset();
        if (r.guid == kBaked && baked) return *baked;
        return std::nullopt;
    };
    return a;
}

void Register2D(RuntimeRegistry& reg) {
    navigation_x_physics::RegisterRuntime(reg);
    tilemap_x_navigation::RegisterRuntime(reg);
    game_x_navigation::RegisterRuntime(reg);
}

std::vector<const NavSourceInfo*> Sources(const RuntimeRegistry& reg) {
    std::vector<const NavSourceInfo*> out;
    for (const auto& c : reg.Contributions<NavSourceInfo>(kNavSourcePoint)) out.push_back(c.item);
    return out;
}

// 2D のシーン 1 つを焼いて再生する (タイルの地図と、範囲 (0,0) - (16,10))。
struct Play2D {
    Scene scene = Flat();
    std::string baked;
    game_production::AssetAccess assets;
    RuntimeRegistry reg;
    std::vector<game_production::SystemEvent> events;
    int volume = 0;

    Play2D() {
        PutMap(scene);
        volume = Put(scene, "範囲", {8, 5});
        AddTo<NavMeshVolume2D>(scene, volume).size = {16, 10};
        Register2D(reg);
        assets = Assets(&baked);
    }
    NavData Bake2D() {
        const Worlds worlds = WorldsOf(scene);
        const auto v = FindVolume(scene, worlds, volume);
        NavInput in;
        CollectInput(scene, worlds, *v, Sources(reg), &assets, {}, in);
        const BakeOptions o = BakeOptionsOf(*v, scene.Setting<NavSettings>()->agentTypes.front());
        NavData d;
        CHECK((Bake(in, o, {}, nullptr, d, nullptr)));
        return d;
    }
    void BakeIt() {
        NavFileHead h;
        h.agentType = 1;
        baked = WriteNavFile(Bake2D(), h);
        Get<NavMeshVolume2D>(scene, volume).baked = AssetRef{kBaked};
    }
    void Step(int n) {
        for (int i = 0; i < n; ++i) {
            game_production::SystemContext ctx{scene, 1.f / 60};
            ctx.assets = &assets;
            ctx.events = &events;
            ctx.registry = &reg;
            RunNavigation(ctx);
        }
    }
    Vec2 At(int id) { return Get<space2d::Transform2D>(scene, id).position; }
    int Count(const char* name) const {
        int n = 0;
        for (const auto& e : events) n += e.name == name ? 1 : 0;
        return n;
    }
};

}  // namespace

RM_TEST(Nav2DCollectsTilesCollidersAndWalls) {
    Play2D play;
    const int box = Put(play.scene, "箱", {4, 5});
    AddTo<physics::Collider2D>(play.scene, box).size = {2, 2};
    const int moving = Put(play.scene, "転がる箱", {12, 5});
    AddTo<physics::Collider2D>(play.scene, moving);
    AddTo<physics::Rigidbody>(play.scene, moving).motion = physics::Motion::Dynamic;
    const int polygon = Put(play.scene, "池", {12, 8});
    NavArea& a = AddTo<NavArea>(play.scene, polygon);
    a.shape = NavAreaShape::Polygon;
    a.points = {{-1, -1}, {1, -1}, {0, 1}};
    a.wall = true;
    const Worlds worlds = WorldsOf(play.scene);
    const auto v = FindVolume(play.scene, worlds, play.volume);
    CHECK(v && v->flat && Near(v->bounds.min.x, 0) && Near(v->bounds.max.x, 16) && Near(v->bounds.max.z, 10));
    NavInput in;
    CHECK((CollectInput(play.scene, worlds, *v, Sources(play.reg), &play.assets, {}, in)));
    CHECK(in.Triangles() == 2);  // 床は範囲の長方形
    // 壁: タイル (縦の列は 1 つにまとまる + タグのマス 3 つ) + 動かないコライダー + 多角形。動く箱は入らない。
    CHECK(in.walls.size() == 1 + 3 + 1 + 1);
    // ナビの形「入れない」で、コライダーを外す。
    AddTo<NavGeometry>(play.scene, box).mode = NavGeometryMode::Exclude;
    NavInput in2;
    CollectInput(play.scene, WorldsOf(play.scene), *v, Sources(play.reg), &play.assets, {}, in2);
    CHECK(in2.walls.size() == in.walls.size() - 1);
    // タイルを切る。
    Get<NavMeshVolume2D>(play.scene, play.volume).tiles = false;
    const Worlds w3 = WorldsOf(play.scene);
    NavInput in3;
    CollectInput(play.scene, w3, *FindVolume(play.scene, w3, play.volume), Sources(play.reg), &play.assets, {}, in3);
    CHECK(in3.walls.size() == 1);
}

RM_TEST(Nav2DFingerprintSeesTilesAndCarriesTheRules) {
    Play2D play;
    const NavAgentType& type = play.scene.Setting<NavSettings>()->agentTypes.front();
    auto print = [&] {
        const Worlds w = WorldsOf(play.scene);
        return Fingerprint(play.scene, w, *FindVolume(play.scene, w, play.volume), type, Sources(play.reg), &play.assets);
    };
    const uint64_t before = print();
    CHECK(print() == before);
    const int box = Put(play.scene, "箱", {4, 5});
    AddTo<physics::Collider2D>(play.scene, box);
    const uint64_t withBox = print();
    CHECK(withBox != before);
    Get<space2d::Transform2D>(play.scene, box).position = {5, 5};
    CHECK(print() != withBox);
}

RM_TEST(Nav2DAgentWalksAroundTheTileWall) {
    Play2D play;
    play.BakeIt();
    const int agent = Put(play.scene, "敵", {2, 2});
    AddTo<game_x_navigation::NavAgent>(play.scene, agent).speed = 4;
    play.Step(1);
    const auto* api = static_cast<const RmNavApi3*>(ScriptNavPart3().table);
    game_production::ScriptWorld sw;
    sw.scene = &play.scene;
    const float to[3] = {13, 4, 0};
    CHECK(api->v2.v1.setDestination(&sw, static_cast<uint64_t>(agent), to) == 1);
    float highest = 0;
    for (int i = 0; i < 60 * 8; ++i) {
        play.Step(1);
        highest = std::max(highest, play.At(agent).y);
    }
    CHECK(Near(play.At(agent).x, 13, 0.3f) && Near(play.At(agent).y, 4, 0.3f));
    CHECK(highest > 8.f);  // 壁 (y 0 .. 8) の上を回る
    CHECK(play.Count(kNavArrivedEvent) == 1);
    CHECK(Near(Get<space2d::Transform2D>(play.scene, agent).rotation, 0));  // (2D は向きを回さない)
    // 道だけ・一番近い点 (2D)。
    const float a[2] = {2, 2}, b[2] = {13, 4};
    float pts[2 * 64];
    int n = 0;
    CHECK(api->findPath2D(&sw, a, b, pts, 64, &n) == 1 && n >= 3);
    CHECK(api->raycast2D(&sw, a, b) == 0);
    float out[2];
    const float inWall[2] = {8.5f, 4};
    CHECK(api->closestPoint2D(&sw, inWall, out) == 1 && std::fabs(out[0] - 8.5f) > 0.5f);
    RmNavAgentState st{};
    CHECK(api->v2.v1.state(&sw, static_cast<uint64_t>(agent), &st) == 1 && st.arrived == 1);
}

RM_TEST(Nav2DFaceTurnsTheAgent) {
    Play2D play;
    play.BakeIt();
    const int agent = Put(play.scene, "車", {2, 2});
    game_x_navigation::NavAgent& c = AddTo<game_x_navigation::NavAgent>(play.scene, agent);
    c.face2D = true;
    c.turnSpeed = 3600;
    play.Step(1);
    NavWorldOf(play.scene).SetDestination(agent, ToNav({2, 7}));
    play.Step(60);
    CHECK(Near(Get<space2d::Transform2D>(play.scene, agent).rotation, 90, 10));  // 上へ: +90 度
}

RM_TEST(NavGridFromTheTilemap) {
    Play2D play;
    std::vector<NavGridData> grids;
    tilemap_x_navigation::CollectGrids(play.scene, WorldsOf(play.scene), &play.assets, grids);
    CHECK(grids.size() == 1);
    if (grids.empty()) return;
    const NavGridData& g = grids.front();
    CHECK(g.x0 == 0 && g.y0 == 0 && g.width == 16 && g.height == 10);
    CHECK(g.Cost(0, 0) == 1 && g.Cost(8, 0) == 0 && g.Cost(8, 7) == 0 && g.Cost(8, 9) == 1);  // 壁の列 (y 0 .. 7)
    CHECK(g.Cost(11, 1) == 0 && g.Cost(10, 1) == 1);  // タグ「通れない」
    CHECK(g.Cost(20, 0) == 0);                        // タイルの無い所
    CHECK((GridCellCenter(g, {2, 3}).x == 2.5f && GridCellOf(g, {2.9f, 3.1f}) == GridCell{2, 3}));
}

RM_TEST(NavGridAgentWalksCellByCell) {
    Play2D play;
    const int agent = Put(play.scene, "勇者", {1.5f, 1.5f});
    AddTo<NavGridAgent>(play.scene, agent).speed = 6;
    play.Step(1);
    const auto* api = static_cast<const RmNavApi3*>(ScriptNavPart3().table);
    game_production::ScriptWorld sw;
    sw.scene = &play.scene;
    const float to[3] = {14.5f, 1.5f, 0};
    CHECK(api->v2.v1.setDestination(&sw, static_cast<uint64_t>(agent), to) == 1);
    bool throughWall = false;
    float highest = 0;
    Vec2 last = play.At(agent);
    for (int i = 0; i < 60 * 8; ++i) {
        play.Step(1);
        const Vec2 p = play.At(agent);
        throughWall = throughWall || (p.x > 8 && p.x < 9 && p.y < 8);
        highest = std::max(highest, p.y);
        CHECK(std::fabs(p.x - last.x) + std::fabs(p.y - last.y) < 0.2f);  // (跳ばずに進む)
        CHECK(Near(p.x - std::floor(p.x), 0.5f, 0.01f) || Near(p.y - std::floor(p.y), 0.5f, 0.01f));  // (4 方向: 縦か横はマスの真ん中)
        last = p;
    }
    CHECK(!throughWall && highest >= 8.f);
    CHECK(Near(play.At(agent).x, 14.5f, 0.01f) && Near(play.At(agent).y, 1.5f, 0.01f));
    CHECK(play.Count(kNavArrivedEvent) == 1);
    RmNavAgentState st{};
    CHECK(api->v2.v1.state(&sw, static_cast<uint64_t>(agent), &st) == 1 && st.arrived == 1 && st.hasPath == 0);
    // 道だけ。
    const float a[2] = {1.5f, 1.5f}, b[2] = {14.5f, 1.5f};
    float pts[2 * 128];
    int four = 0, eight = 0;
    CHECK(api->gridFindPath(&sw, a, b, 4, pts, 128, &four) == 1);
    CHECK(api->gridFindPath(&sw, a, b, 8, pts, 128, &eight) == 1);
    CHECK(eight < four);
}

RM_TEST(NavGridAgentsReserveCells) {
    Play2D play;
    const int first = Put(play.scene, "1", {1.5f, 9.5f}), second = Put(play.scene, "2", {5.5f, 9.5f});
    AddTo<NavGridAgent>(play.scene, first).speed = 4;
    AddTo<NavGridAgent>(play.scene, second).speed = 4;
    play.Step(1);
    NavWorld& w = NavWorldOf(play.scene);
    w.SetGridDestination(first, {5.5f, 9.5f});  // 向かい合って入れ替わる
    w.SetGridDestination(second, {1.5f, 9.5f});
    float closest = 100;
    for (int i = 0; i < 60 * 10; ++i) {
        play.Step(1);
        const Vec2 a = play.At(first), b = play.At(second);
        closest = std::min(closest, std::hypot(a.x - b.x, a.y - b.y));
    }
    CHECK(closest > 0.9f);  // 同じマスに入らない
    CHECK(Near(play.At(first).x, 5.5f, 0.01f) && Near(play.At(second).x, 1.5f, 0.01f));
}

RM_TEST(Nav2DDoorClosesWithoutRebaking) {
    Play2D play;
    const int door = Put(play.scene, "扉", {8.5f, 9});  // 壁の上の通り道 (y 8 .. 10) をふさぐ
    NavArea& a = AddTo<NavArea>(play.scene, door);
    a.area = "0";
    a.size = {1, 2.4f, 1};
    play.BakeIt();
    const int agent = Put(play.scene, "敵", {2, 2});
    AddTo<game_x_navigation::NavAgent>(play.scene, agent).speed = 6;
    play.Step(1);
    CHECK(NavWorld::SetAreaClosed(play.scene, door, true));
    NavWorldOf(play.scene).SetDestination(agent, ToNav({13, 4}));
    play.Step(60 * 4);
    CHECK(play.At(agent).x < 8.5f);
    CHECK(NavWorld::SetAreaClosed(play.scene, door, false));
    NavWorldOf(play.scene).SetDestination(agent, ToNav({13, 4}));
    play.Step(60 * 8);
    CHECK(Near(play.At(agent).x, 13, 0.3f));
}

// --- 段階 7: ゲームの中の焼き直し・遠い区画・群れのスレッド -------------------------------------------
namespace {

// 焼き直しが始まって終わり、差し替わるまで刻む。
void WaitRebake(Play2D& play) {
    for (int i = 0; i < 600; ++i) {
        play.Step(1);
        NavWorld& w = NavWorldOf(play.scene);
        w.WaitForRebakes();
        if (!w.Rebaking()) break;
    }
    play.Step(2);
}

}  // namespace

RM_TEST(NavRuntimeBakeFromNothingAndAfterAChange) {
    Play2D play;  // (焼かない: 焼いた物が無い)
    Get<NavMeshVolume2D>(play.scene, play.volume).runtimeBake = true;
    const int agent = Put(play.scene, "敵", {2, 2});
    AddTo<game_x_navigation::NavAgent>(play.scene, agent).speed = 6;
    play.Step(1);
    WaitRebake(play);
    NavWorld& w = NavWorldOf(play.scene);
    CHECK(w.Meshes().size() == 1 && !w.Meshes()[0].mesh->Empty());
    w.SetDestination(agent, ToNav({13, 4}));
    play.Step(60 * 8);
    CHECK(Near(play.At(agent).x, 13, 0.3f));
    // 通り道 (壁の上の y 8 .. 10) をふさぐ壁を足すと、焼き直して渡れなくなる。
    const int block = Put(play.scene, "塞ぐ壁", {8.5f, 9});
    AddTo<physics::Collider2D>(play.scene, block).size = {1, 2.4f};
    play.Step(20);
    WaitRebake(play);
    const navigation::NavPath path = w.Meshes()[0].mesh->FindPath(ToNav({13, 4}), ToNav({2, 2}));
    CHECK(path.status == navigation::NavPath::Status::Partial);
    // スクリプトから (版 4)。
    const auto* api = static_cast<const RmNavApi4*>(ScriptNavPart4().table);
    game_production::ScriptWorld sw;
    sw.scene = &play.scene;
    CHECK(api->rebake(&sw, 0) == 1 && api->isRebaking(&sw) == 1);
    WaitRebake(play);
    CHECK(api->isRebaking(&sw) == 0);
}

RM_TEST(NavStreamUnloadsFarTiles) {
    NavInput in;  // 60 x 12 の床
    in.AddTriangle({0, 0, 0}, {0, 0, 12}, {60, 0, 12}, kAreaNormal);
    in.AddTriangle({0, 0, 0}, {60, 0, 12}, {60, 0, 0}, kAreaNormal);
    BakeOptions o;
    o.bounds = {{0, -1, 0}, {60, 2, 12}};
    o.agent.cellSize = 0.1f;
    o.agent.cellHeight = 0.05f;
    NavData d;
    CHECK(Bake(in, o, {}, nullptr, d, nullptr));
    NavMesh mesh;
    CHECK(mesh.Load(d, nullptr));
    const size_t all = mesh.Tiles();
    CHECK(all >= 8);
    const NavMesh::Center here[] = {{{2, 0, 6}, 0}};
    CHECK(mesh.Stream(d, here, 8));
    CHECK(mesh.Tiles() < all && mesh.Tiles() >= 1);
    CHECK(mesh.FindPath({2, 0, 6}, {58, 0, 6}).status != NavPath::Status::Found);
    const NavMesh::Center both[] = {{{2, 0, 6}, 0}, {{58, 0, 6}, 60}};
    CHECK(mesh.Stream(d, both, 8));
    CHECK(mesh.Tiles() == all);
    CHECK(mesh.FindPath({2, 0, 6}, {58, 0, 6}).status == NavPath::Status::Found);
}

RM_TEST(NavCrowdOnAThreadArrivesLikeOnTheMainThread) {
    for (const bool threaded : {false, true}) {
        Play2D play;
        play.scene.Setting<NavSettings>()->crowdThreadFrom = threaded ? 1 : 0;
        play.BakeIt();
        std::vector<int> agents;
        for (int i = 0; i < 6; ++i) {
            agents.push_back(Put(play.scene, "敵", {1.5f + static_cast<float>(i), 1.5f}));
            game_x_navigation::NavAgent& c = AddTo<game_x_navigation::NavAgent>(play.scene, agents.back());
            c.speed = 5;
            c.stoppingDistance = 0.4f;  // (隣の者に押されて、ぴったりには寄れないことがある)
        }
        play.Step(1);
        for (size_t i = 0; i < agents.size(); ++i) NavWorldOf(play.scene).SetDestination(agents[i], ToNav({13.5f, 2.5f + static_cast<float>(i)}));
        play.Step(60 * 10);
        CHECK(play.Count(kNavArrivedEvent) == 6);
    }
}

// --- 段階 7: 2D の線と障害物・自動のつなぎの線 ------------------------------------------------------------
RM_TEST(Nav2DLinkJumpsAcrossTheWall) {
    Play2D play;
    const int link = Put(play.scene, "線", {6.5f, 2});
    NavLink& l = AddTo<NavLink>(play.scene, link);
    l.end = {4, 0, 0};  // (2D の終わりは X と Y)
    l.move = NavLinkMove::Jump;
    play.BakeIt();
    const int agent = Put(play.scene, "敵", {2, 2});
    AddTo<game_x_navigation::NavAgent>(play.scene, agent).speed = 4;
    play.Step(1);
    NavWorldOf(play.scene).SetDestination(agent, ToNav({13, 2}));
    float highest = 0;
    for (int i = 0; i < 60 * 6; ++i) {
        play.Step(1);
        highest = std::max(highest, play.At(agent).y);
    }
    CHECK(Near(play.At(agent).x, 13, 0.4f));
    CHECK(highest > 2.5f && highest < 4.f);  // 壁 (y 0 .. 8) を回らずに、線を跳んで (画面の上へ弧)
}

RM_TEST(Nav2DObstacleCutsAHole) {
    Play2D play;
    Get<NavMeshVolume2D>(play.scene, play.volume).obstacles = true;
    play.BakeIt();
    const int block = Put(play.scene, "置いた岩", {8.5f, 9});
    NavObstacle& o = AddTo<NavObstacle>(play.scene, block);
    o.size = {1, 2.4f, 1};
    o.stillTime = 0.1f;
    play.Step(60);
    NavWorld& w = NavWorldOf(play.scene);
    CHECK(w.Meshes()[0].mesh->FindPath(ToNav({2, 2}), ToNav({13, 4})).status == navigation::NavPath::Status::Partial);
}

RM_TEST(NavSideAgentJumpsUpToThePlatform) {
    Play2D play;
    Scene& sc = play.scene;
    // 床と高い足場をコライダーで (タイルの地図とは別の所)。
    auto box = [&](Vec2 at, Vec2 size) {
        const int id = Put(sc, "固い", at);
        AddTo<physics::Collider2D>(sc, id).size = size;
    };
    box({110, 0.5f}, {20, 1});
    box({115, 2.5f}, {4, 1});
    const int vol = Put(sc, "横", {110, 4});
    NavSideVolume& v = AddTo<NavSideVolume>(sc, vol);
    v.size = {20, 8};
    const int agent = Put(sc, "忍者", {102, 1.5f});
    AddTo<NavSideAgent>(sc, agent).footOffset = 0.5f;
    play.Step(2);
    const auto* api = static_cast<const RmNavApi3*>(ScriptNavPart3().table);
    game_production::ScriptWorld sw;
    sw.scene = &sc;
    const float to[3] = {115, 3, 0};
    CHECK(api->v2.v1.setDestination(&sw, static_cast<uint64_t>(agent), to) == 1);
    play.Step(60 * 6);
    CHECK(Near(play.At(agent).x, 115, 0.3f) && Near(play.At(agent).y, 3.5f, 0.05f));
    CHECK(play.Count(kNavArrivedEvent) == 1 && play.Count(kNavJumpEvent) >= 1);
    RmNavAgentState st{};
    CHECK(api->v2.v1.state(&sw, static_cast<uint64_t>(agent), &st) == 1 && st.arrived == 1);
}

// 跳ぶ途中で止めても、宙で止まらず足場に着いてから止まる。
RM_TEST(NavSideAgentStopsOnGroundNotInTheAir) {
    Play2D play;
    Scene& sc = play.scene;
    auto box = [&](Vec2 at, Vec2 size) {
        const int id = Put(sc, "固い", at);
        AddTo<physics::Collider2D>(sc, id).size = size;
    };
    box({110, 0.5f}, {20, 1});
    box({115, 2.5f}, {4, 1});
    const int vol = Put(sc, "横", {110, 4});
    AddTo<NavSideVolume>(sc, vol).size = {20, 8};
    const int agent = Put(sc, "忍者", {102, 1.5f});
    AddTo<NavSideAgent>(sc, agent).footOffset = 0.5f;
    play.Step(2);
    const auto* api = static_cast<const RmNavApi3*>(ScriptNavPart3().table);
    game_production::ScriptWorld sw;
    sw.scene = &sc;
    const float to[3] = {115, 3, 0};
    CHECK(api->v2.v1.setDestination(&sw, static_cast<uint64_t>(agent), to) == 1);
    for (int i = 0; i < 600 && play.Count(kNavJumpEvent) == 0; ++i) play.Step(1);
    CHECK(play.Count(kNavJumpEvent) >= 1);
    play.Step(3);  // (跳んでいる途中)
    NavWorldOf(sc).Stop(agent);
    play.Step(120);
    const float y = play.At(agent).y;
    CHECK(Near(y, 1.5f, 0.05f) || Near(y, 3.5f, 0.05f));
}

// すり抜け床 (コライダー (2D) の「片側からだけ当たる」とタイルの「上からだけ乗れる」) は、向きを持って横から見るナビへ。
RM_TEST(NavSideCollectsOneWayCollidersAndTiles) {
    Play2D play;
    Scene& sc = play.scene;
    const int floor = Put(sc, "すり抜け床", {110, 2});
    physics::Collider2D& c = AddTo<physics::Collider2D>(sc, floor);
    c.size = {4, 0.5f};
    c.oneWay = true;
    const int roof = Put(sc, "下向き", {110, 5});
    Get<space2d::Transform2D>(sc, roof).rotation = 180;  // (物と一緒に回る: 上 -> 下)
    physics::Collider2D& r = AddTo<physics::Collider2D>(sc, roof);
    r.size = {4, 0.5f};
    r.oneWay = true;
    // タイル: 上下反転したすり抜け床は下向き。
    const int grid = Put(sc, "タイルマップ 2", {0, 0});
    AddTo<game_x_tilemap::TileGrid>(sc, grid);
    const int layer = sc.Create("床の層", grid, Scene::kEnd);
    AddTo<space2d::Transform2D>(sc, layer).position = {100, 0};
    game_x_tilemap::TileLayer& l = AddTo<game_x_tilemap::TileLayer>(sc, layer);
    l.tileset = AssetRef{kSet};
    std::vector<uint32_t> cells(tilemap::kChunkCells, 0);
    cells[0] = tilemap::MakeTile(1, 4, 0);
    cells[5] = tilemap::MakeTile(1, 4, 0, tilemap::kFlipY);
    cells[9] = tilemap::MakeTile(1, 1, 0);
    l.chunks.push_back({0, 0, paint::EncodeRuns(std::span<const uint32_t>(cells))});
    const int vol = Put(sc, "横", {110, 4});
    AddTo<NavSideVolume>(sc, vol).size = {20, 8};
    const Worlds worlds = WorldsOf(sc);
    const std::vector<SideVolume> vols = SideVolumes(sc, worlds);
    CHECK(vols.size() == 1);
    if (vols.size() != 1) return;
    const navigation::SideInput in = SideInputOf(sc, worlds, vols[0], Sources(play.reg), &play.assets);
    int up = 0, down = 0, firm = 0;
    for (const navigation::SideSolid& s : in.solids) {
        if (s.oneWayUp.x == 0 && s.oneWayUp.y == 0) ++firm;
        else if (Near(s.oneWayUp.y, 1, 0.01f) && Near(s.oneWayUp.x, 0, 0.01f)) ++up;
        else if (Near(s.oneWayUp.y, -1, 0.01f) && Near(s.oneWayUp.x, 0, 0.01f)) ++down;
    }
    CHECK(up == 2 && down == 2 && firm >= 1);
}

// 横の動く者が、すり抜け床の上から真下へ降りる (NavJump の number 2)。
RM_TEST(NavSideAgentDropsThroughAOneWayFloor) {
    Play2D play;
    Scene& sc = play.scene;
    auto box = [&](Vec2 at, Vec2 size, bool oneWay) {
        const int id = Put(sc, "床", at);
        physics::Collider2D& c = AddTo<physics::Collider2D>(sc, id);
        c.size = size;
        c.oneWay = oneWay;
    };
    box({110, 0.5f}, {20, 1}, false);
    box({110, 2.75f}, {6, 0.5f}, true);
    const int vol = Put(sc, "横", {110, 4});
    AddTo<NavSideVolume>(sc, vol).size = {20, 8};
    const int agent = Put(sc, "忍者", {110, 3.5f});
    AddTo<NavSideAgent>(sc, agent).footOffset = 0.5f;
    play.Step(2);
    CHECK(Near(play.At(agent).y, 3.5f, 0.05f));  // (すり抜け床の上に立つ)
    NavWorldOf(sc).SetSideDestination(agent, {110, 1});
    play.Step(60 * 3);
    CHECK(Near(play.At(agent).x, 110, 0.3f) && Near(play.At(agent).y, 1.5f, 0.05f));
    int drops = 0;
    for (const auto& e : play.events) drops += e.name == kNavJumpEvent && e.number == 2.0 ? 1 : 0;
    CHECK(drops == 1 && play.Count(kNavArrivedEvent) == 1);
    // 上へは下から跳んで抜ける (端へ回らない: 横にほとんど動かない)。
    NavWorldOf(sc).SetSideDestination(agent, {110, 3});
    float away = 0;
    for (int i = 0; i < 60 * 3; ++i) {
        play.Step(1);
        away = std::max(away, std::fabs(play.At(agent).x - 110));
    }
    CHECK(Near(play.At(agent).y, 3.5f, 0.05f) && away < 0.5f);
}

// はしご: 部品「はしご (ナビ)」と、タイルのタグ「はしご」(縦に続くマスで 1 本。当たりを切った層も)。
RM_TEST(NavSideCollectsLaddersFromComponentsAndTiles) {
    Play2D play;
    Scene& sc = play.scene;
    const int ladder = Put(sc, "はしご", {110, 3});
    AddTo<NavLadder>(sc, ladder).size = {1, 4};
    const int grid = Put(sc, "タイルマップ 2", {0, 0});
    AddTo<game_x_tilemap::TileGrid>(sc, grid);
    const int layer = sc.Create("はしごの層", grid, Scene::kEnd);
    AddTo<space2d::Transform2D>(sc, layer).position = {100, 0};
    game_x_tilemap::TileLayer& l = AddTo<game_x_tilemap::TileLayer>(sc, layer);
    l.tileset = AssetRef{kSet};
    l.collision = false;
    std::vector<uint32_t> cells(tilemap::kChunkCells, 0);
    for (int y = 0; y < 3; ++y) cells[static_cast<size_t>(y * tilemap::kChunkSize + 4)] = tilemap::MakeTile(1, 5, 0);
    l.chunks.push_back({0, 0, paint::EncodeRuns(std::span<const uint32_t>(cells))});
    const int vol = Put(sc, "横", {110, 4});
    AddTo<NavSideVolume>(sc, vol).size = {20, 8};
    const Worlds worlds = WorldsOf(sc);
    const std::vector<SideVolume> vols = SideVolumes(sc, worlds);
    CHECK(vols.size() == 1);
    if (vols.size() != 1) return;
    const navigation::SideInput in = SideInputOf(sc, worlds, vols[0], Sources(play.reg), &play.assets);
    CHECK(in.ladders.size() == 2);
    bool tiles = false, part = false;
    for (const std::vector<Vec2>& ld : in.ladders) {
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (const Vec2& q : ld) x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), y0 = std::min(y0, q.y), y1 = std::max(y1, q.y);
        tiles = tiles || (Near(x0, 104) && Near(x1, 105) && Near(y0, 0) && Near(y1, 3));
        part = part || (Near(x0, 109.5f) && Near(x1, 110.5f) && Near(y0, 1) && Near(y1, 5));
    }
    CHECK(tiles && part);
    // はしごを動かすと、足場の網の指紋が変わる (作り直す)。
    const NavSettings& settings = *sc.Setting<NavSettings>();
    const uint64_t before = SideFingerprint(sc, worlds, vols[0], settings, Sources(play.reg), &play.assets);
    Get<space2d::Transform2D>(sc, ladder).position = {111, 3};
    const Worlds moved = WorldsOf(sc);
    CHECK(SideFingerprint(sc, moved, vols[0], settings, Sources(play.reg), &play.assets) != before);
}

// 横の動く者が、はしごで高い足場へ登る (NavClimb 1 → 0)。
RM_TEST(NavSideAgentClimbsALadder) {
    Play2D play;
    Scene& sc = play.scene;
    auto box = [&](Vec2 at, Vec2 size) {
        const int id = Put(sc, "床", at);
        AddTo<physics::Collider2D>(sc, id).size = size;
    };
    box({110, 0.5f}, {20, 1});
    box({105, 4.875f}, {6, 0.25f});  // (x 102 .. 108、上が y 5)
    const int ladder = Put(sc, "はしご", {108.5f, 3});
    AddTo<NavLadder>(sc, ladder).size = {1, 4};
    const int vol = Put(sc, "横", {110, 4});
    AddTo<NavSideVolume>(sc, vol).size = {20, 8};
    const int agent = Put(sc, "忍者", {114, 1.5f});
    NavSideAgent& a = AddTo<NavSideAgent>(sc, agent);
    a.footOffset = 0.5f;
    a.climbSpeed = 2;
    play.Step(2);
    NavWorldOf(sc).SetSideDestination(agent, {104, 5});
    float highestX = 0;
    for (int i = 0; i < 60 * 8; ++i) {
        play.Step(1);
        const Vec2 at = play.At(agent);
        if (at.y > 2 && at.y < 4.5f) highestX = at.x;  // (登っている間の X)
    }
    CHECK(Near(play.At(agent).x, 104, 0.3f) && Near(play.At(agent).y, 5.5f, 0.05f));
    CHECK(Near(highestX, 108.5f, 0.01f));
    int grab = 0, release = 0;
    for (const auto& e : play.events) {
        if (e.name != kNavClimbEvent) continue;
        (e.number == 1.0 ? grab : release) += 1;
    }
    CHECK(grab == 1 && release == 1 && play.Count(kNavArrivedEvent) == 1);
}

// 横の動く者が、急な坂 (60 度。回した箱) を重力で速くなりながら滑り降りる (NavSlide 1 → 0)。
RM_TEST(NavSideAgentSlidesDownASteepSlope) {
    Play2D play;
    Scene& sc = play.scene;
    auto box = [&](Vec2 at, Vec2 size, float degrees) {
        const int id = Put(sc, "床", at);
        Get<space2d::Transform2D>(sc, id).rotation = degrees;
        AddTo<physics::Collider2D>(sc, id).size = size;
    };
    box({110, 0.5f}, {20, 1}, 0);
    box({103, 3}, {6, 4}, 0);  // (台: x 100 .. 106、上が y 5)
    // 坂: 上の面が (106, 5) から右下へ 60 度。厚さ 1 の板の上の面の真ん中から、板の真ん中へ。
    const float c = 0.5f, sn = -0.8660254f, length = 5.5f;
    const Vec2 top{106 + c * length * 0.5f, 5 + sn * length * 0.5f}, normal{-sn, c};
    box({top.x - normal.x * 0.5f, top.y - normal.y * 0.5f}, {length, 1}, -60);
    const int vol = Put(sc, "横", {110, 4});
    AddTo<NavSideVolume>(sc, vol).size = {20, 8};
    const int agent = Put(sc, "忍者", {102, 5.5f});
    AddTo<NavSideAgent>(sc, agent).footOffset = 0.5f;
    play.Step(2);
    NavWorldOf(sc).SetSideDestination(agent, {114, 1});
    float walk = 0, fastest = 0;
    Vec2 prev = play.At(agent);
    for (int i = 0; i < 60 * 8; ++i) {
        play.Step(1);
        const Vec2 at = play.At(agent);
        const float moved = std::hypot(at.x - prev.x, at.y - prev.y);
        if (prev.y > 5.4f && at.y > 5.4f) walk = std::max(walk, moved);       // (台の上を歩く)
        if (prev.y < 5.2f && at.y > 1.8f) fastest = std::max(fastest, moved);  // (坂の上)
        prev = at;
    }
    CHECK(Near(play.At(agent).x, 114, 0.3f) && Near(play.At(agent).y, 1.5f, 0.05f));
    CHECK(walk > 0 && fastest > walk * 1.5f);
    int start = 0, stop = 0;
    for (const auto& e : play.events) {
        if (e.name != kNavSlideEvent) continue;
        (e.number == 1.0 ? start : stop) += 1;
    }
    CHECK(start == 1 && stop == 1 && play.Count(kNavArrivedEvent) == 1);
}

// 動く床 (④): 部品「道に沿って動く」とコライダー (2D) を持つ物は動く物で、上の面が道に沿って通る所を差し出す。
RM_TEST(NavSideCollectsMovingPlatforms) {
    Play2D play;
    Scene& sc = play.scene;
    const int rail = Put(sc, "道", {100, 0});
    path::Path& road = AddTo<path::Path>(sc, rail);
    road.smooth = false;
    road.points = {path::PathPoint{{7, 0.75f, 0}}, path::PathPoint{{13, 0.75f, 0}}};
    const int floor = Put(sc, "動く床", {107, 0.75f});
    AddTo<physics::Collider2D>(sc, floor).size = {2, 0.5f};
    path::PathFollower& f = AddTo<path::PathFollower>(sc, floor);
    f.path.id = static_cast<uint64_t>(rail);
    const int still = Put(sc, "床", {103, 0.5f});
    AddTo<physics::Collider2D>(sc, still).size = {6, 1};
    const int vol = Put(sc, "横", {110, 4});
    AddTo<NavSideVolume>(sc, vol).size = {20, 8};
    CHECK(path_x_navigation::Moves(*sc.Find(floor)) && !path_x_navigation::Moves(*sc.Find(still)));
    std::vector<NavPlatform> platforms;
    path_x_navigation::CollectPlatforms(sc, WorldsOf(sc), platforms);
    CHECK(platforms.size() == 1);
    if (platforms.size() != 1) return;
    const NavPlatform& p = platforms[0];
    CHECK(p.entity == floor && p.ride && !p.closed && Near(p.half, 1) && Near(p.top.y, 0.25f) && p.track.size() > 20);
    CHECK(Near(p.track.front().x, 107) && Near(p.track.front().y, 1) && Near(p.track.back().x, 113) && Near(p.track.back().y, 1));
    // 足場の網には、動く床は固い物ではなく動く床として入る。
    path_x_navigation::RegisterRuntime(play.reg);
    const Worlds worlds = WorldsOf(sc);
    const std::vector<SideVolume> sides = SideVolumes(sc, worlds);
    CHECK(sides.size() == 1);
    if (sides.size() != 1) return;
    SideInput in = SideInputOf(sc, worlds, sides[0], Sources(play.reg), &play.assets);
    // (固い物は止まっている床だけ。地図のタイルは範囲の外でも入ることがあるので、床の通る所に固い物が無いかで見る)
    auto onRoute = [](const SideInput& x) {
        int n = 0;
        for (const SideSolid& s : x.solids) {
            for (const Vec2 q : s.outline) n += q.x > 106.5f && q.x < 113.5f && q.y > -1 && q.y < 3 ? 1 : 0;
        }
        return n;
    };
    CHECK(onRoute(in) == 0 && in.platforms.size() == 1 && in.platforms[0].id == floor);
    // 乗れない床: 固い物にも動く床にもならない。
    AddTo<NavMovingFloor>(sc, floor).ride = false;
    platforms.clear();
    path_x_navigation::CollectPlatforms(sc, WorldsOf(sc), platforms);
    CHECK(platforms.size() == 1 && !platforms[0].ride);
    in = SideInputOf(sc, worlds, sides[0], Sources(play.reg), &play.assets);
    CHECK(onRoute(in) == 0 && in.platforms.empty());
    // 止まっている床。
    CHECK(path_x_navigation::PlatformMoving(sc, floor));
    f.playOnStart = false;
    CHECK(!path_x_navigation::PlatformMoving(sc, floor));
}

// 横の動く者が、跳べない穴を動く床に乗って渡る (NavRide 1 → 0)。止まっている床・乗れない床には乗らない。
RM_TEST(NavSideAgentRidesAMovingPlatform) {
    auto scene = [](bool ride, bool play, int& agent) {
        auto p = std::make_unique<Play2D>();
        Scene& sc = p->scene;
        path_x_2d::RegisterRuntime(p->reg);
        path::RegisterRuntime(p->reg);
        path_x_navigation::RegisterRuntime(p->reg);
        auto box = [&](Vec2 at, Vec2 size) {
            const int id = Put(sc, "床", at);
            AddTo<physics::Collider2D>(sc, id).size = size;
        };
        box({103, 0.5f}, {6, 1});  // (x 100 .. 106)
        box({117, 0.5f}, {6, 1});  // (x 114 .. 120)
        const int rail = Put(sc, "道", {100, 0});
        path::Path& road = AddTo<path::Path>(sc, rail);
        road.smooth = false;
        road.points = {path::PathPoint{{7, 0.75f, 0}, 0.5f}, path::PathPoint{{13, 0.75f, 0}, 0.5f}};
        const int floor = Put(sc, "動く床", {107, 0.75f});
        AddTo<physics::Collider2D>(sc, floor).size = {2, 0.5f};
        path::PathFollower& f = AddTo<path::PathFollower>(sc, floor);
        f.path.id = static_cast<uint64_t>(rail);
        f.speed = 3;
        f.end = path::PathEnd::PingPong;
        f.facing = path::PathFacing::Keep;
        f.playOnStart = play;
        if (!ride) AddTo<NavMovingFloor>(sc, floor).ride = false;
        const int vol = Put(sc, "横", {110, 4});
        AddTo<NavSideVolume>(sc, vol).size = {20, 8};
        agent = Put(sc, "忍者", {102, 1.5f});
        AddTo<NavSideAgent>(sc, agent).footOffset = 0.5f;
        return p;
    };
    auto run = [](Play2D& play, int agent, int frames) {
        bool overPit = false;
        for (int i = 0; i < frames; ++i) {
            game_production::SystemContext ctx{play.scene, 1.f / 60};
            ctx.assets = &play.assets;
            ctx.events = &play.events;
            ctx.registry = &play.reg;
            path::RunPath(ctx);
            RunNavigation(ctx);
            if (i == 1) NavWorldOf(play.scene).SetSideDestination(agent, {118, 1});
            const Vec2 at = play.At(agent);
            overPit = overPit || (at.x > 107.5f && at.x < 112.5f && Near(at.y, 1.5f, 0.05f));
        }
        return overPit;
    };
    int agent = 0;
    auto play = scene(true, true, agent);
    const bool overPit = run(*play, agent, 60 * 15);
    CHECK(overPit);
    CHECK(Near(play->At(agent).x, 118, 0.3f) && Near(play->At(agent).y, 1.5f, 0.05f));
    int on = 0, off = 0;
    for (const auto& e : play->events) {
        if (e.name != kNavRideEvent) continue;
        (e.number == 1.0 ? on : off) += 1;
    }
    CHECK(on == 1 && off == 1 && play->Count(kNavArrivedEvent) == 1);
    // 止まっている床 (Play で始めない)・乗れない床: 乗らない (ほかに道が無いので、そこへは行けない)。
    for (const bool ride : {true, false}) {
        auto stay = scene(ride, !ride, agent);
        run(*stay, agent, 60 * 4);
        CHECK(stay->At(agent).x < 106.5f && stay->Count(kNavRideEvent) == 0);
    }
}

// 見本「ナビの見本 (2D)」の焼いた物は、そのシーンのものか。焼き直す: 環境変数 RM_REBAKE_NAV_TEMPLATE=1。
RM_TEST(NavTemplate2DIsBaked) {
    const std::filesystem::path root = rmtest::RepoRoot() / L"plugins" / L"rm_engine" / L"game_x_navigation" /
                                       L"templates" / L"nav_2d" / L"Assets";
    std::string why;
    const auto text = platform::ReadFileBytes(root / L"Scenes" / L"Main.rmscene", &why);
    CHECK(text.has_value());
    if (!text) return;
    const auto doc = game_production::ReadSceneFile(*text, &why);
    CHECK(doc.has_value());
    if (!doc) return;
    Scene s = Flat();
    s.Load(*doc);
    RuntimeRegistry reg;
    navigation_x_physics::RegisterRuntime(reg);
    const auto sources = Sources(reg);
    const Worlds worlds = WorldsOf(s);
    const auto vols = Volumes(s, worlds);
    CHECK(vols.size() == 1);
    if (vols.size() != 1) return;
    const NavAgentType& type = *FindAgentType(*s.Setting<NavSettings>(), vols[0].volume.agentType);
    const std::string print = FingerprintText(Fingerprint(s, worlds, vols[0], type, sources, nullptr));
    const std::filesystem::path file = root / L"Navigation" / L"2D.rmnav";
    char* rebake = nullptr;
    size_t len = 0;
    if (_dupenv_s(&rebake, &len, "RM_REBAKE_NAV_TEMPLATE") == 0 && rebake) {
        free(rebake);
        NavInput in;
        CHECK(CollectInput(s, worlds, vols[0], sources, nullptr, {}, in));
        NavData d;
        CHECK(Bake(in, BakeOptionsOf(vols[0], type), {}, nullptr, d, nullptr));
        NavFileHead h;
        h.engine = kEngineVersion;
        h.agentType = type.id;
        h.agentName = type.name;
        h.fingerprint = print;
        CHECK(platform::WriteFileAtomic(file, WriteNavFile(d, h), &why));
    }
    const auto bytes = platform::ReadFileBytes(file, &why);
    CHECK(bytes.has_value());
    if (!bytes) return;
    NavFileHead head;
    const auto data = ReadNavFile(*bytes, &head, &why);
    CHECK(data.has_value() && !data->tiles.empty());
    CHECK(head.fingerprint == print);
    CHECK(vols[0].volume.baked.guid == "9d4a1c6e2b8f4a7d9c3e5f1b0a6d8e42");
    // 敵の所からプレイヤーまで道がある。
    NavMesh mesh;
    CHECK(mesh.Load(*data, nullptr));
    CHECK(mesh.FindPath(ToNav({14, 8.5f}), ToNav({2, 2})).status == NavPath::Status::Found);
}
