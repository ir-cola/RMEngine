// ナビゲーション (plugins/rm_engine/navigation と、そのつなぎ): 焼く (平らな床・急な坂・低い天井・半径・橋の上と下・
// 同じ入力で同じバイト)・道 (壁を回る・エリアの費用で遠回り・通れないエリア・外の点)・.rmnav の往復と知らないチャンク・
// シーンから焼く物を集める (メッシュ・コライダー・ナビの形・動く物)・指紋・作業スレッドの焼く仕事。設計 docs/NAVIGATION.md 10 章。

#include "Test.h"

#include "base/Utf.h"
#include "core/RuntimeRegistry.h"
#include "core/reflect/Data.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_navigation/editor/NavBake.h"
#include "rm_engine/game_x_navigation/runtime/NavScene.h"
#include "rm_engine/game_x_navigation/runtime/NavWorld.h"
#include "rm_engine/game_x_navigation/runtime/Register.h"
#include "rm_engine/game_x_navigation/runtime/ScriptNav.h"
#include "rm_engine/game_x_navigation/runtime/sdk/RMNavAbi.h"
#include "rm_engine/game_production/runtime/SceneFile.h"
#include "base/Version.h"
#include "platform/Shell.h"
#include "rm_engine/navigation/runtime/AutoLinks.h"
#include "rm_engine/navigation/runtime/Bake.h"
#include "rm_engine/navigation/runtime/Crowd.h"
#include "rm_engine/navigation/runtime/NavFile.h"
#include "rm_engine/navigation/runtime/Query.h"
#include "rm_engine/navigation/runtime/SideNav.h"
#include "rm_engine/navigation_x_3d/runtime/Register.h"
#include "rm_engine/navigation_x_animation/runtime/Register.h"
#include "rm_engine/game_x_animation/runtime/ParamFeed.h"
#include "rm_engine/game_x_animation/runtime/RootMotionSink.h"
#include "rm_engine/navigation_x_physics/runtime/Register.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/space3d/runtime/Primitives.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>

using namespace rm;
using namespace rm::navigation;
using game_production::Scene;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

// 形 (3D 空間の ShapeMesh: 表は外から見て反時計回り = エンジンの決まり) を大きさ・回転・位置で置いて足す。
void AddShape(NavInput& in, space3d::Shape shape, Vec3 scale, Vec3 pos, Vec3 rotation = {}, uint8_t area = kAreaNormal) {
    const space3d::MeshData m = space3d::ShapeMesh(shape);
    space3d::Transform t;
    t.position = pos, t.rotation = rotation, t.scale = scale;
    const space3d::Mat4 world = space3d::LocalMatrix(t);
    for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        in.AddTriangle(space3d::TransformPoint(world, m.vertices[m.indices[i]].position), space3d::TransformPoint(world, m.vertices[m.indices[i + 1]].position),
                       space3d::TransformPoint(world, m.vertices[m.indices[i + 2]].position), area);
    }
}

// 平らな床 (幅 `w` x 奥行き `d`、y = 0。平面の形は 10 x 10)。
void Floor(NavInput& in, float w, float d, float y = 0) { AddShape(in, space3d::Shape::Plane, {w / 10, 1, d / 10}, {0, y, 0}); }

BakeOptions Options(Vec3 lo, Vec3 hi, float cell = 0.2f) {
    BakeOptions o;
    o.bounds = {lo, hi};
    o.agent.cellSize = cell;
    o.agent.cellHeight = cell * 0.5f;
    return o;
}

NavData BakeOk(const NavInput& in, const BakeOptions& o) {
    NavData d;
    std::string err;
    CHECK(Bake(in, o, {}, nullptr, d, &err));
    CHECK(err.empty());
    return d;
}

}  // namespace

RM_TEST(NavBakeFlatFloorIsOneWalkableSurface) {
    NavInput in;
    Floor(in, 10, 10);
    const NavData d = BakeOk(in, Options({-6, -1, -6}, {6, 3, 6}));
    CHECK(!d.Empty());
    NavMesh mesh;
    CHECK(mesh.Load(d, nullptr));
    CHECK(!mesh.Empty());
    // 床の真ん中に点がある (y は床の高さ)。表の向き (エンジンの決まり) が Recast と違うと、ここで床にならない。
    const auto p = mesh.ClosestPoint({0, 0.5f, 0});
    CHECK(p.has_value());
    if (p) CHECK(Near(p->y, 0, 0.15f));
    // 角から角へはまっすぐ (障害物が無い)。
    const NavPath path = mesh.FindPath({-4, 0, -4}, {4, 0, 4});
    CHECK(path.status == NavPath::Status::Found);
    CHECK(Near(path.length, std::sqrt(2.f) * 8, 0.3f));
    // 壊れた区画 (途中で切れた: 頭の個数より短い) は読まない (Detour は長さを確かめずに個数どおりに読む)。
    NavData cut = d;
    CHECK(!cut.tiles.empty());
    if (!cut.tiles.empty()) {
        cut.tiles[0].data.resize(cut.tiles[0].data.size() / 2);
        NavMesh broken;
        std::string why;
        CHECK(!broken.Load(cut, &why) && !why.empty());
        // 区画の数があふれる頭 (壊れたファイル) でも、区画そのものが正しければ読める。
        NavData big = d;
        big.tilesX = big.tilesZ = 2000000000;
        CHECK(broken.Load(big, &why) && !broken.Empty());
    }
}

RM_TEST(NavBakeSteepSlopeIsNotWalkable) {
    NavInput in;
    AddShape(in, space3d::Shape::Plane, {1, 1, 1}, {0, 0, 0}, {0, 0, 60});  // 60 度 (登れる坂は 45 度)
    const NavData d = BakeOk(in, Options({-6, -6, -6}, {6, 6, 6}));
    CHECK(d.Empty());
    NavInput gentle;
    AddShape(gentle, space3d::Shape::Plane, {1, 1, 1}, {0, 0, 0}, {0, 0, 20});  // 20 度は歩ける
    CHECK(!BakeOk(gentle, Options({-6, -6, -6}, {6, 6, 6})).Empty());
}

RM_TEST(NavBakeLowCeilingIsNotWalkedUnder) {
    NavInput in;
    Floor(in, 10, 10);
    AddShape(in, space3d::Shape::Box, {12, 0.2f, 12}, {0, 1.1f, 0});  // 天井の下は 1 m (体の高さは 1.8 m)
    NavMesh mesh;
    CHECK(mesh.Load(BakeOk(in, Options({-7, -1, -7}, {7, 4, 7})), nullptr));
    CHECK(!mesh.ClosestPoint({0, 0, 0}, {0.5f, 0.3f, 0.5f}).has_value());  // 床の高さには無い
    const auto top = mesh.ClosestPoint({0, 1.3f, 0}, {0.5f, 0.3f, 0.5f});    // 天井の上は歩ける
    CHECK(top.has_value());
    if (top) CHECK(Near(top->y, 1.2f, 0.15f));
}

RM_TEST(NavBakeKeepsTheRadiusFromTheEdge) {
    NavInput in;
    Floor(in, 10, 10);
    NavMesh mesh;
    CHECK(mesh.Load(BakeOk(in, Options({-6, -1, -6}, {6, 3, 6})), nullptr));
    const auto p = mesh.ClosestPoint({4.99f, 0, 0}, {1, 1, 1});
    CHECK(p.has_value());
    if (p) {
        CHECK(p->x < 5 - 0.3f + 0.21f);  // 縁から半径 (0.3 m) だけ離れる (箱 1 つ分の誤差)
        CHECK(p->x > 5 - 0.3f - 0.41f);
    }
}

RM_TEST(NavBakeBridgeAboveAndBelowAreSeparate) {
    NavInput in;
    Floor(in, 10, 10);
    AddShape(in, space3d::Shape::Box, {10, 0.2f, 2}, {0, 3, 0});  // 床の上 3 m の橋
    NavMesh mesh;
    CHECK(mesh.Load(BakeOk(in, Options({-6, -1, -6}, {6, 5, 6})), nullptr));
    const auto low = mesh.ClosestPoint({0, 0, 0}, {0.5f, 0.5f, 0.5f});
    const auto high = mesh.ClosestPoint({0, 3.2f, 0}, {0.5f, 0.5f, 0.5f});
    CHECK(low.has_value() && high.has_value());
    if (low && high) {
        CHECK(Near(low->y, 0, 0.15f));
        CHECK(Near(high->y, 3.1f, 0.15f));
    }
}

RM_TEST(NavBakeSameInputSameBytes) {
    NavInput in;
    Floor(in, 20, 20);
    AddShape(in, space3d::Shape::Box, {1, 2, 8}, {0, 1, 0});
    BakeOptions one = Options({-11, -1, -11}, {11, 4, 11});
    one.threads = 1;
    BakeOptions many = one;
    many.threads = 4;
    const NavData a = BakeOk(in, one), b = BakeOk(in, many);
    CHECK(a.tiles.size() > 1);
    NavFileHead h;
    h.engine = "0.0.0";
    CHECK(WriteNavFile(a, h) == WriteNavFile(b, h));
    CHECK(WriteNavFile(a, h) == WriteNavFile(BakeOk(in, one), h));
}

RM_TEST(NavPathGoesAroundAWall) {
    NavInput in;
    Floor(in, 20, 20);
    AddShape(in, space3d::Shape::Box, {1, 2, 14}, {0, 1, 0});  // 真ん中の壁 (z -7 .. 7)
    NavMesh mesh;
    CHECK(mesh.Load(BakeOk(in, Options({-11, -1, -11}, {11, 4, 11})), nullptr));
    const NavPath path = mesh.FindPath({-5, 0, 0}, {5, 0, 0});
    CHECK(path.status == NavPath::Status::Found);
    CHECK(path.points.size() >= 4);  // 壁の端で曲がる
    CHECK(path.length > 2 * std::sqrt(25.f + 49.f) - 0.5f);
    // まっすぐは壁に当たる。
    CHECK(!mesh.Raycast({-5, 0, 0}, {5, 0, 0}));
    CHECK(mesh.Raycast({-5, 0, 8.5f}, {5, 0, 8.5f}));
    // 外の点。
    CHECK(mesh.FindPath({-50, 0, 0}, {5, 0, 0}).status == NavPath::Status::StartOff);
    CHECK(mesh.FindPath({-5, 0, 0}, {50, 0, 0}).status == NavPath::Status::EndOff);
    NavMesh empty;
    CHECK(empty.FindPath({0, 0, 0}, {1, 0, 0}).status == NavPath::Status::NoMesh);
}

RM_TEST(NavPathAvoidsCostlyAndBlockedAreas) {
    NavInput in;
    Floor(in, 20, 10);
    NavAreaVolume swamp;
    swamp.outline = {{-2, -3}, {2, -3}, {2, 3}, {-2, 3}};  // 真ん中の沼 (床の奥行きは -5 .. 5)
    swamp.minY = -1, swamp.maxY = 1;
    swamp.area = 1;
    in.volumes.push_back(swamp);
    NavMesh mesh;
    CHECK(mesh.Load(BakeOk(in, Options({-11, -1, -6}, {11, 3, 6})), nullptr));
    NavFilter cheap;
    const NavPath straight = mesh.FindPath({-8, 0, 0}, {8, 0, 0}, cheap);
    CHECK(straight.status == NavPath::Status::Found);
    CHECK(straight.length < 16.5f);
    NavFilter costly;
    costly.costs[1] = 20;
    const NavPath around = mesh.FindPath({-8, 0, 0}, {8, 0, 0}, costly);
    CHECK(around.status == NavPath::Status::Found);
    CHECK(around.length > 17.f);  // 沼をよける
    // 沼の多角形のエリアの番号は 1。
    std::vector<NavPolygon> polys;
    mesh.PolygonsOf(polys);
    bool sawSwamp = false;
    for (const NavPolygon& p : polys) sawSwamp = sawSwamp || p.area == 1;
    CHECK(sawSwamp);

    // 通れないエリア: 奥行きいっぱいの沼は渡れない (一番近い所まで)。
    NavInput wide;
    Floor(wide, 20, 10);
    swamp.outline = {{-2, -6}, {2, -6}, {2, 6}, {-2, 6}};
    wide.volumes.push_back(swamp);
    NavMesh m2;
    CHECK(m2.Load(BakeOk(wide, Options({-11, -1, -6}, {11, 3, 6})), nullptr));
    std::bitset<64> blocked;
    blocked.set(1);
    m2.SetBlockedAreas(blocked);
    CHECK(m2.FindPath({-8, 0, 0}, {8, 0, 0}).status != NavPath::Status::Found);
    m2.SetBlockedAreas({});
    CHECK(m2.FindPath({-8, 0, 0}, {8, 0, 0}).status == NavPath::Status::Found);
}

RM_TEST(NavFileRoundTripAndUnknowns) {
    NavInput in;
    Floor(in, 10, 10);
    const NavData d = BakeOk(in, Options({-6, -1, -6}, {6, 3, 6}));
    NavFileHead h;
    h.engine = "0.0.35";
    h.agentType = 3;
    h.agentName = "大きい敵";
    h.fingerprint = FingerprintText(0x1234abcdULL);
    h.extra.Set("future", json::Value("keep me"));
    std::string bytes = WriteNavFile(d, h);
    NavFileHead back;
    std::string err;
    auto r = ReadNavFile(bytes, &back, &err);
    CHECK(r.has_value());
    if (!r) return;
    CHECK(r->tiles == d.tiles);
    CHECK(r->agent == d.agent);
    CHECK(r->tilesX == d.tilesX && r->tilesZ == d.tilesZ && r->maxPolysPerTile == d.maxPolysPerTile);
    CHECK(back.agentType == 3 && back.agentName == "大きい敵" && back.engine == "0.0.35");
    CHECK(back.fingerprint == "000000001234abcd");
    CHECK(back.extra.Get("future").IsString() && back.extra.Get("future").AsString() == "keep me");
    CHECK(WriteNavFile(*r, back) == bytes);  // 知らないキーを書き戻す
    // 知らないチャンクは飛ばす。
    std::string more = bytes;
    more.append("ZZZZ", 4);
    const uint64_t n = 3;
    more.append(reinterpret_cast<const char*>(&n), 8);
    more.append("abc");
    auto r2 = ReadNavFile(more, nullptr, &err);
    CHECK(r2.has_value() && r2->tiles.size() == d.tiles.size());
    // 新しい形式・壊れた物は読まない。
    std::string newer = bytes;
    newer[8] = 9;
    CHECK(!ReadNavFile(newer, nullptr, &err).has_value());
    CHECK(!ReadNavFile(bytes.substr(0, bytes.size() - 5), nullptr, &err).has_value());
    CHECK(!ReadNavFile("hello", nullptr, &err).has_value());
}

// --- シーンから (ゲーム制作 × ナビゲーションとつなぎ) -------------------------------------------------
namespace {

using namespace rm::game_x_navigation;

template <class T>
T& AddTo(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return *static_cast<T*>(s.Find(id)->FindComponent(reflect::TypeOf<T>().name)->value.Get());
}

Scene NavScene() {
    Scene s;
    s.SetSettingTypes({&reflect::TypeOf<NavSettings>()});
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::MeshRenderer>(), &reflect::TypeOf<NavMeshVolume>(),
                         &reflect::TypeOf<NavGeometry>(), &reflect::TypeOf<NavArea>(), &reflect::TypeOf<physics::Rigidbody>(),
                         &reflect::TypeOf<physics::Collider>(), &reflect::TypeOf<NavAgent>(), &reflect::TypeOf<NavLink>(),
                         &reflect::TypeOf<NavObstacle>()});
    return s;
}

int PutShape(Scene& s, const char* name, game_x_3d::MeshShape shape, Vec3 pos, Vec3 scale) {
    const int id = s.Create(name);
    space3d::Transform& t = AddTo<space3d::Transform>(s, id);
    t.position = pos, t.scale = scale;
    AddTo<game_x_3d::MeshRenderer>(s, id).shape = shape;
    return id;
}

std::vector<const NavSourceInfo*> SourcesOf(const RuntimeRegistry& reg) {
    std::vector<const NavSourceInfo*> out;
    for (const auto& c : reg.Contributions<NavSourceInfo>(kNavSourcePoint)) out.push_back(c.item);
    return out;
}

}  // namespace

RM_TEST(NavCollectFromSceneFollowsTheRules) {
    RuntimeRegistry reg;
    navigation_x_3d::RegisterRuntime(reg);
    navigation_x_physics::RegisterRuntime(reg);
    const auto sources = SourcesOf(reg);
    CHECK(sources.size() == 3);  // (メッシュ・コライダー・コライダー 2D)
    CHECK(reg.Contributions<NavMoverInfo>(kNavMoverPoint).size() == 1);

    Scene s = NavScene();
    const int floor = PutShape(s, "床", game_x_3d::MeshShape::Plane, {0, 0, 0}, {2, 1, 2});  // 20 x 20
    const int wall = PutShape(s, "壁", game_x_3d::MeshShape::Box, {0, 1, 0}, {1, 2, 14});
    const int deco = PutShape(s, "飾り", game_x_3d::MeshShape::Box, {5, 0.5f, 5}, {1, 1, 1});
    AddTo<NavGeometry>(s, deco).mode = NavGeometryMode::Exclude;
    const int crate = PutShape(s, "箱 (動く)", game_x_3d::MeshShape::Box, {-5, 0.5f, 5}, {1, 1, 1});
    AddTo<physics::Rigidbody>(s, crate).motion = physics::Motion::Dynamic;
    const int distant = PutShape(s, "遠い", game_x_3d::MeshShape::Box, {500, 0, 0}, {1, 1, 1});
    const int vol = s.Create("1階");
    AddTo<space3d::Transform>(s, vol).position = {0, 1, 0};
    AddTo<NavMeshVolume>(s, vol).size = {22, 6, 22};
    (void)floor, (void)wall, (void)distant;

    const Worlds worlds = WorldsOf(s);
    const auto v = FindVolume(s, worlds, vol);
    CHECK(v.has_value());
    if (!v) return;
    CHECK(Near(v->bounds.min.y, -2) && Near(v->bounds.max.x, 11));
    NavInput in;
    CHECK(CollectInput(s, worlds, *v, sources, nullptr, {}, in));
    // 床 (2 三角形) + 壁の箱 (12)。飾り (入れない)・動く箱・遠い箱は入らない。
    CHECK(in.Triangles() == 14);

    // 焼いて道: 壁を回る。
    navigation::BakeOptions o;
    o.bounds = v->bounds;
    o.agent = AgentOf(*FindAgentType(*s.Setting<NavSettings>(), v->volume.agentType));
    NavData d;
    CHECK(navigation::Bake(in, o, {}, nullptr, d, nullptr));
    NavMesh mesh;
    CHECK(mesh.Load(d, nullptr));
    CHECK(mesh.FindPath({-5, 0, 0}, {5, 0, 0}).points.size() >= 4);

    // 「歩けない」の物は壁 (エリア 0)、「エリアを決める」はその番号。
    NavGeometry& g = AddTo<NavGeometry>(s, wall);
    g.mode = NavGeometryMode::Area;
    g.area = "2";
    CHECK(CollectInput(s, WorldsOf(s), *v, sources, nullptr, {}, in));
    int areaTwo = 0;
    for (const uint8_t a : in.areas) areaTwo += a == 2 ? 1 : 0;
    CHECK(areaTwo == 12);
    // ボリュームの欄で「メッシュを焼く」を切ると、何も入らない (コライダーが無いため)。
    NavVolume off = *v;
    off.volume.meshes = false;
    CHECK(CollectInput(s, WorldsOf(s), off, sources, nullptr, {}, in));
    CHECK(in.Triangles() == 0);
}

RM_TEST(NavCollectStaticColliders) {
    RuntimeRegistry reg;
    navigation_x_physics::RegisterRuntime(reg);
    const auto sources = SourcesOf(reg);
    Scene s = NavScene();
    const int box = s.Create("床 (コライダー)");
    AddTo<space3d::Transform>(s, box).position = {0, -0.5f, 0};
    AddTo<physics::Collider>(s, box).size = {20, 1, 20};
    const int ball = s.Create("球 (動く)");
    AddTo<space3d::Transform>(s, ball).position = {0, 2, 0};
    AddTo<physics::Collider>(s, ball).shape = physics::Shape::Sphere;
    AddTo<physics::Rigidbody>(s, ball);
    const int trig = s.Create("トリガー");
    AddTo<physics::Collider>(s, trig).trigger = true;
    const int vol = s.Create("範囲");
    AddTo<space3d::Transform>(s, vol);
    AddTo<NavMeshVolume>(s, vol).size = {20, 6, 20};
    const Worlds worlds = WorldsOf(s);
    NavInput in;
    CHECK(CollectInput(s, worlds, *FindVolume(s, worlds, vol), sources, nullptr, {}, in));
    CHECK(in.Triangles() == 12);  // 箱だけ
    CHECK(navigation_x_physics::Moves(*s.Find(ball)));
    CHECK(!navigation_x_physics::Moves(*s.Find(box)));
}

RM_TEST(NavFingerprintAndIds) {
    RuntimeRegistry reg;
    navigation_x_3d::RegisterRuntime(reg);
    const auto sources = SourcesOf(reg);
    Scene s = NavScene();
    const int floor = PutShape(s, "床", game_x_3d::MeshShape::Plane, {0, 0, 0}, {1, 1, 1});
    const int vol = s.Create("範囲");
    AddTo<space3d::Transform>(s, vol);
    AddTo<NavMeshVolume>(s, vol);
    const NavSettings& settings = *s.Setting<NavSettings>();
    const NavAgentType& type = *FindAgentType(settings, "1");
    auto print = [&] {
        const Worlds w = WorldsOf(s);
        return Fingerprint(s, w, *FindVolume(s, w, vol), type, sources, nullptr);
    };
    const uint64_t a = print();
    CHECK(print() == a);
    static_cast<space3d::Transform*>(s.Find(floor)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get())->position.x = 1;
    CHECK(print() != a);
    NavAgentType bigger = type;
    bigger.radius = 0.6f;
    const Worlds w = WorldsOf(s);
    CHECK(Fingerprint(s, w, *FindVolume(s, w, vol), bigger, sources, nullptr) != print());

    CHECK(AreaCodeOf("0") == kAreaNormal && AreaCodeOf("5") == 5 && AreaCodeOf("x") == kAreaNormal && AreaCodeOf("99") == kAreaNormal);
    CHECK(AreaIdOfCode(kAreaNormal) == 0 && AreaIdOfCode(5) == 5);
    CHECK(FindAgentType(settings, "42") == &settings.agentTypes.front());  // 無い型: 最初の型
    CHECK(NewAreaKindId(settings) == 3);
    CHECK(FilterOf(settings).costs[1] == 3.f);  // 既定の「沼」
    CHECK(BlockedOf(settings).test(2));          // 既定の「立入禁止」
}

RM_TEST(NavSettingsKeepUnknownKeys) {
    NavSettings s;
    json::Value v = reflect::Save(s);
    v.Set("later", json::Value(7));
    NavSettings back;
    reflect::Unknowns unknowns;
    reflect::Load(back, v, &unknowns);
    CHECK(back.areas.size() == 3 && back.agentTypes.size() == 1);
    CHECK(reflect::Save(back, &unknowns).Get("later").AsInt() == 7);
}

RM_TEST(NavBakeJobWritesTheFile) {
    RuntimeRegistry reg;
    navigation_x_3d::RegisterRuntime(reg);
    Scene s = NavScene();
    PutShape(s, "床", game_x_3d::MeshShape::Plane, {0, 0, 0}, {1, 1, 1});
    const int vol = s.Create("範囲 <1>");
    AddTo<space3d::Transform>(s, vol);
    AddTo<NavMeshVolume>(s, vol).size = {12, 4, 12};
    const Worlds worlds = WorldsOf(s);
    BakeJob job;
    job.scene = s;
    job.volume = *FindVolume(s, worlds, vol);
    job.type = s.Setting<NavSettings>()->agentTypes.front();
    job.sources = SourcesOf(reg);
    const std::filesystem::path dir = rmtest::TempPath(L"rm_nav_test");
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    job.out = dir / L"Navigation" / PathFromUtf8(FileNameOf(job.volume.name) + ".rmnav");
    CHECK(FileNameOf(job.volume.name) == "範囲 _1_");
    job.head.engine = "0.0.35";
    job.head.fingerprint = "00";
    int calls = 0;
    const BakeOutcome r = RunBake(job, {}, [&](int, int) { ++calls; });
    CHECK(r.ok);
    CHECK(r.triangles == 2);
    CHECK(calls > 0);
    CHECK(std::filesystem::exists(job.out));
    std::filesystem::remove_all(dir, ec);
    // やめる合図が立っていると、焼かずにやめる。
    std::stop_source stop;
    stop.request_stop();
    const BakeOutcome s2 = RunBake(job, stop.get_token(), nullptr);
    CHECK(!s2.ok && s2.stopped);
}

// --- 段階 2: 群れ・Play の間のナビの世界・スクリプト・見本の焼いた物 -----------------------------------------
RM_TEST(NavCrowdWalksAroundTheWallToTheTarget) {
    NavInput in;
    Floor(in, 20, 20);
    AddShape(in, space3d::Shape::Box, {1, 2, 14}, {0, 1, 0});
    NavMesh mesh;
    CHECK(mesh.Load(BakeOk(in, Options({-11, -1, -11}, {11, 4, 11})), nullptr));
    NavCrowd crowd;
    CHECK(crowd.Init(mesh, 8, 0.5f));
    AgentParams p;
    p.maxSpeed = 4;
    p.maxAcceleration = 20;
    const int a = crowd.Add({-5, 0, 0}, p);
    CHECK(a >= 0);
    CHECK(crowd.Add({-50, 0, 0}, p) == -1);  // ナビメッシュの外
    CHECK(crowd.SetTarget(a, {5, 0, 0}));
    crowd.Update(1.f / 60);
    CHECK(crowd.View(a).target == AgentView::Target::Moving);
    CHECK(crowd.Remaining(a) > 16.f);  // 壁を回る道
    std::vector<Vec3> path;
    crowd.Path(a, path);
    CHECK(path.size() >= 3);
    float walked = 0;
    Vec3 last = crowd.View(a).position;
    for (int i = 0; i < 60 * 12 && crowd.Remaining(a) > 0.2f; ++i) {
        crowd.Update(1.f / 60);
        const Vec3 now = crowd.View(a).position;
        walked += std::sqrt((now.x - last.x) * (now.x - last.x) + (now.z - last.z) * (now.z - last.z));
        CHECK(!(now.x > -0.5f && now.x < 0.5f && now.z > -7 && now.z < 7));  // 壁を抜けない
        last = now;
    }
    CHECK(crowd.Remaining(a) <= 0.2f);
    CHECK(Near(last.x, 5, 0.4f) && Near(last.z, 0, 0.4f));
    CHECK(walked > 16.f);
    crowd.ClearTarget(a);
    CHECK(crowd.View(a).target == AgentView::Target::None);
}

RM_TEST(NavTurnTowardTurnsTheShortWay) {
    CHECK(Near(game_x_navigation::TurnToward(0, {1, 0, 0}, 1000), 90));  // +X は 90 度 (+Z が 0)
    CHECK(Near(game_x_navigation::TurnToward(0, {1, 0, 0}, 30), 30));    // 多くて 30 度
    CHECK(Near(game_x_navigation::TurnToward(170, {-0.1f, 0, -1}, 1000), 185.7106f, 0.01f));  // 180 をまたいで短い方へ
    CHECK(Near(game_x_navigation::TurnToward(45, {0, 0, 0}, 1000), 45));  // 向きなし
    // (Transform の回転 Y が 90 度のとき、+Z が +X を向く: 3D 空間の決まりと合っている)
    const space3d::Mat4 r = space3d::RotationMatrix({0, 90, 0});
    const Vec3 f = space3d::TransformPoint(r, {0, 0, 1});
    CHECK(Near(f.x, 1) && Near(f.z, 0));
}

// 置けなかったときの知らせ: ゲームの中で焼き直す前の空のメッシュでは「外にいます」と言わない (ROADMAP 20)。
RM_TEST(NavOffMeshNoteWaitsForTheRuntimeBake) {
    using game_x_navigation::OffMeshNote;
    using game_x_navigation::OffMeshNoteOf;
    CHECK(OffMeshNoteOf(true, true, true, true, 0) == OffMeshNote::Wait);       // 空 + ゲームの中で焼く: 黙って待つ
    CHECK(OffMeshNoteOf(true, true, true, false, 3) == OffMeshNote::Wait);
    CHECK(OffMeshNoteOf(true, true, false, true, 0) == OffMeshNote::NotBaked);  // 空のまま: 「まだ歩ける面が無い」
    CHECK(OffMeshNoteOf(false, false, false, false, 0) == OffMeshNote::NoMesh);
    CHECK(OffMeshNoteOf(true, false, true, true, 0) == OffMeshNote::Off);       // 焼けた後: 本当に外
    CHECK(OffMeshNoteOf(true, false, false, true, 2) == OffMeshNote::OffOrFull);
}

namespace {

// 床と壁のシーン + 焼いた物 (バイト列) を持つ AssetAccess。
struct NavPlay {
    Scene scene = NavScene();
    std::string baked;
    game_production::AssetAccess assets;
    RuntimeRegistry reg;
    std::vector<game_production::SystemEvent> events;
    int agent = 0;

    NavPlay() {
        PutShape(scene, "床", game_x_3d::MeshShape::Plane, {0, 0, 0}, {2, 1, 2});
        PutShape(scene, "壁", game_x_3d::MeshShape::Box, {0, 1, 0}, {1, 2, 14});
        const int vol = scene.Create("1階");
        AddTo<space3d::Transform>(scene, vol).position = {0, 1, 0};
        AddTo<NavMeshVolume>(scene, vol).size = {22, 6, 22};
        navigation_x_3d::RegisterRuntime(reg);
        game_x_navigation::RegisterRuntime(reg);
        const Worlds worlds = WorldsOf(scene);
        const auto v = FindVolume(scene, worlds, vol);
        std::vector<const NavSourceInfo*> sources = SourcesOf(reg);
        NavInput in;
        CollectInput(scene, worlds, *v, sources, nullptr, {}, in);
        navigation::BakeOptions o;
        o.bounds = v->bounds;
        o.agent = AgentOf(scene.Setting<NavSettings>()->agentTypes.front());
        NavData d;
        navigation::Bake(in, o, {}, nullptr, d, nullptr);
        NavFileHead h;
        h.agentType = 1;
        baked = WriteNavFile(d, h);
        static_cast<NavMeshVolume*>(scene.Find(vol)->FindComponent(reflect::TypeOf<NavMeshVolume>().name)->value.Get())->baked = AssetRef{"00000000000000000000000000000abc"};
        std::string* b = &baked;
        assets.bytes = [b](const AssetRef& r) -> std::optional<std::string> {
            if (r.guid == "00000000000000000000000000000abc") return *b;
            return std::nullopt;
        };
        agent = scene.Create("敵");
        AddTo<space3d::Transform>(scene, agent).position = {-5, 0.5f, 0};
        AddTo<NavAgent>(scene, agent).speed = 4;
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
    Vec3 Position() {
        return static_cast<space3d::Transform*>(scene.Find(agent)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get())->position;
    }
};

}  // namespace

RM_TEST(NavWorldWalksTheAgentAndSendsArrived) {
    NavPlay play;
    NavWorldOf(play.scene).SetDestination(play.agent, {5, 0, 0});  // (読む前に頼んでよい)
    play.Step(1);
    NavWorld* w = FindNavWorld(play.scene);
    CHECK(w && w->Loaded() && w->Meshes().size() == 1);
    const NavWorld::Agent* a = w ? w->FindAgent(play.agent) : nullptr;
    CHECK(a && a->index >= 0 && a->hasTarget);
    CHECK(Near(play.Position().y, 0, 0.2f));  // 足元がナビメッシュの上に
    play.Step(60 * 10);
    CHECK(Near(play.Position().x, 5, 0.3f) && Near(play.Position().z, 0, 0.3f));
    int arrived = 0;
    for (const auto& e : play.events) arrived += e.name == kNavArrivedEvent && e.target == play.agent ? 1 : 0;
    CHECK(arrived == 1);
    a = w->FindAgent(play.agent);
    CHECK(a && a->arrived && !a->hasTarget);
    // 向きは進んだ向き (最後は +X へ回り込んで着く)。
    const auto rot = static_cast<space3d::Transform*>(play.scene.Find(play.agent)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get())->rotation;
    CHECK(std::isfinite(rot.y));
    // スクリプトが動かしたら (Transform を書いた)、そこから歩き直す。
    static_cast<space3d::Transform*>(play.scene.Find(play.agent)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get())->position = {5, 0, -8};
    w->SetDestination(play.agent, {5, 0, 8});
    play.Step(60 * 6);
    CHECK(Near(play.Position().x, 5, 0.3f) && Near(play.Position().z, 8, 0.3f));
    // 止まる: 行き先があっても動かない。
    w->SetDestination(play.agent, {-5, 0, 8});
    w->Stop(play.agent);
    play.Step(30);
    CHECK(Near(play.Position().x, 5, 0.3f));
    w->Resume(play.agent);
    play.Step(60);
    CHECK(play.Position().x < 4.f);
    // 部品を外すと群れから外れる。
    play.scene.RemoveComponent(play.agent, reflect::TypeOf<NavAgent>().name);
    play.Step(1);
    CHECK(w->FindAgent(play.agent) == nullptr);
}

// 穴をあけない障害物 (よける相手) は、動く者の上限の枠を使わない (上限 1 でも、障害物のあとに動く者を置ける)。
RM_TEST(NavObstacleDoesNotTakeAgentSlots) {
    NavPlay play;
    play.scene.Setting<NavSettings>()->maxAgents = 1;
    play.scene.RemoveComponent(play.agent, reflect::TypeOf<NavAgent>().name);
    const int block = play.scene.Create("箱");
    AddTo<space3d::Transform>(play.scene, block).position = {5, 0.5f, 5};
    AddTo<NavObstacle>(play.scene, block).carve = false;
    play.Step(2);  // (障害物が先に群れに入る)
    AddTo<NavAgent>(play.scene, play.agent).speed = 4;
    play.Step(2);
    const NavWorld* w = FindNavWorld(play.scene);
    CHECK(w && w->FindAgent(play.agent) && w->FindAgent(play.agent)->index >= 0);
}

RM_TEST(NavScriptPartAnswers) {
    NavPlay play;
    play.Step(1);
    const auto& part = game_x_navigation::ScriptNavPart();
    CHECK(std::string_view(part.name) == RM_PART_NAV && part.version == RM_PART_NAV_VERSION);
    const auto* api = static_cast<const RmNavApi*>(part.table);
    game_production::ScriptWorld sw;
    sw.scene = &play.scene;
    const float a[3] = {-5, 0, 0}, b[3] = {5, 0, 0};
    float pts[3 * 32];
    int n = 0;
    CHECK(api->findPath(&sw, a, b, pts, 32, &n) == 1);
    CHECK(n >= 4);
    CHECK(api->raycast(&sw, a, b) == 0);  // 壁
    float out[3];
    const float away[3] = {50, 0, 50};
    CHECK(api->closestPoint(&sw, a, out) == 1 && Near(out[1], 0, 0.2f));
    CHECK(api->closestPoint(&sw, away, out) == 0);
    CHECK(api->randomPoint(&sw, a, 3, out) == 1);
    CHECK(api->setDestination(&sw, static_cast<uint64_t>(play.agent), b) == 1);
    CHECK(api->setDestination(&sw, 99999, b) == 0);  // 動く者ではない
    play.Step(2);
    RmNavAgentState st{};
    CHECK(api->state(&sw, static_cast<uint64_t>(play.agent), &st) == 1);
    CHECK(st.onMesh == 1 && st.hasPath == 1 && st.remaining > 10.f);
    CHECK(api->setAreaCost(&sw, "沼", 9) == 1 && api->setAreaCost(&sw, "無いエリア", 9) == 0);
    CHECK(FindNavWorld(play.scene)->Filter(*play.scene.Setting<NavSettings>()).costs[1] == 9.f);
    CHECK(api->setAreaOpen(&sw, "立入禁止", 1) == 1);
    CHECK(!FindNavWorld(play.scene)->Blocked(*play.scene.Setting<NavSettings>()).test(2));
}

// 見本「ナビの見本 (3D)」の焼いた物は、そのシーンのものか (シーンを変えたら焼き直す)。
// 焼き直すとき: 環境変数 RM_REBAKE_NAV_TEMPLATE=1 で RMTests.exe を走らせる (ファイルを書き直す)。
RM_TEST(NavTemplateIsBaked) {
    const std::filesystem::path root = rmtest::RepoRoot() / L"plugins" / L"rm_engine" / L"game_x_navigation" /
                                       L"templates" / L"nav_3d" / L"Assets";
    std::string why;
    const auto text = platform::ReadFileBytes(root / L"Scenes" / L"Main.rmscene", &why);
    CHECK(text.has_value());
    if (!text) return;
    const auto doc = game_production::ReadSceneFile(*text, &why);
    CHECK(doc.has_value());
    if (!doc) return;
    Scene s = NavScene();
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::MeshRenderer>(), &reflect::TypeOf<NavMeshVolume>(),
                         &reflect::TypeOf<NavAgent>(), &reflect::TypeOf<NavGeometry>()});
    s.Load(*doc);
    RuntimeRegistry reg;
    navigation_x_3d::RegisterRuntime(reg);
    navigation_x_physics::RegisterRuntime(reg);
    const auto sources = SourcesOf(reg);
    const Worlds worlds = WorldsOf(s);
    const auto vols = Volumes(s, worlds);
    CHECK(vols.size() == 1);
    if (vols.size() != 1) return;
    const NavAgentType& type = *FindAgentType(*s.Setting<NavSettings>(), vols[0].volume.agentType);
    const std::string print = FingerprintText(Fingerprint(s, worlds, vols[0], type, sources, nullptr));
    const std::filesystem::path file = root / L"Navigation" / PathFromUtf8("1階.rmnav");
    char* rebake = nullptr;
    size_t len = 0;
    if (_dupenv_s(&rebake, &len, "RM_REBAKE_NAV_TEMPLATE") == 0 && rebake) {
        free(rebake);
        NavInput in;
        CHECK(CollectInput(s, worlds, vols[0], sources, nullptr, {}, in));
        navigation::BakeOptions o;
        o.bounds = vols[0].bounds;
        o.agent = AgentOf(type);
        NavData d;
        CHECK(navigation::Bake(in, o, {}, nullptr, d, nullptr));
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
    CHECK(head.fingerprint == print);  // 違う: 見本のシーンが変わった。RM_REBAKE_NAV_TEMPLATE=1 で焼き直す
    CHECK(vols[0].volume.baked.guid == "c1e84b2f7d9a4c3e9f0b6a5d8e2c7b13");
}

// --- 段階 3: よける・動かす人は 1 人だけ (口 mover)・アニメーションへの送り手・体の形 -------------------------------
RM_TEST(NavCrowdAgentsAvoidEachOther) {
    NavInput in;
    Floor(in, 20, 6);  // 狭い通路 (奥行き 6 m)
    NavMesh mesh;
    CHECK(mesh.Load(BakeOk(in, Options({-11, -1, -4}, {11, 3, 4})), nullptr));
    NavCrowd crowd;
    CHECK(crowd.Init(mesh, 8, 0.5f));
    AgentParams p;
    p.maxSpeed = 3;
    p.maxAcceleration = 10;
    p.avoid = 1;
    const int a = crowd.Add({-6, 0, 0}, p), b = crowd.Add({6, 0, 0}, p);
    CHECK(a >= 0 && b >= 0);
    CHECK(crowd.SetTarget(a, {6, 0, 0}) && crowd.SetTarget(b, {-6, 0, 0}));  // 正面から来る 2 人
    float closest = 100;
    for (int i = 0; i < 60 * 10; ++i) {
        crowd.Update(1.f / 60);
        const Vec3 pa = crowd.View(a).position, pb = crowd.View(b).position;
        closest = std::min(closest, std::sqrt((pa.x - pb.x) * (pa.x - pb.x) + (pa.z - pb.z) * (pa.z - pb.z)));
    }
    CHECK(closest > 0.3f * 2 * 0.8f);  // すれ違う (体が重ならない)
    CHECK(Near(crowd.View(a).position.x, 6, 0.5f) && Near(crowd.View(b).position.x, -6, 0.5f));
    // 外から動かす (キャラクター・ルートモーション): 通路を保ったまま。
    AgentParams q = p;
    q.avoid = 0;
    const int c = crowd.Add({-6, 0, 2}, q);
    CHECK(crowd.SetTarget(c, {6, 0, 2}));
    crowd.Update(1.f / 60);
    crowd.MoveTo(c, {-3, 0, 2});
    CHECK(Near(crowd.View(c).position.x, -3, 0.05f));
    CHECK(crowd.View(c).target == AgentView::Target::Moving && Near(crowd.Remaining(c), 9, 0.3f));
}

namespace {

// 口 mover の代わり (テスト): 持ち主・頼まれた速さ・呼ばれた数。
struct FakeMover {
    static inline int owner = 0;
    static inline Vec3 last{};
    static inline int calls = 0;
    static inline int lowCalls = 0;
    static bool Owns(Scene&, int e) { return e == owner; }
    static void Move(Scene&, int, Vec3 v) { last = v, ++calls; }
    static void MoveLow(Scene&, int, Vec3) { ++lowCalls; }
};

}  // namespace

RM_TEST(NavWorldLetsTheMoverMoveIt) {
    NavPlay play;
    FakeMover::owner = play.agent, FakeMover::calls = 0, FakeMover::lowCalls = 0, FakeMover::last = {};
    static const NavMoverInfo kLater{&FakeMover::Owns, &FakeMover::Move, 5, false, nullptr};
    static const NavMoverInfo kFirst{&FakeMover::Owns, &FakeMover::MoveLow, -5, false, nullptr};
    play.reg.Contribute(kNavMoverPoint, kLater);
    play.Step(1);
    FakeMover::calls = 0;
    const Vec3 start = play.Position();
    NavWorldOf(play.scene).SetDestination(play.agent, {-5, 0, 8});
    play.Step(30);
    CHECK(FakeMover::calls == 30);                        // 毎刻み速さを渡す
    CHECK(FakeMover::last.z > 0.5f && FakeMover::last.y == 0);  // 行き先へ (横だけ)
    CHECK(Near(play.Position().x, start.x) && Near(play.Position().z, start.z));  // ナビは位置を書かない
    // 持ち主が動かした分 (ここでは手で) を、ナビは道を保って読む。
    auto* t = static_cast<space3d::Transform*>(play.scene.Find(play.agent)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get());
    t->position.z += 2;
    play.Step(1);
    const NavWorld::Agent* a = FindNavWorld(play.scene)->FindAgent(play.agent);
    CHECK(a && Near(a->view.position.z, t->position.z, 0.1f) && a->hasTarget);
    // 2 人が持ち主と言うと、order の小さいほうだけが動かす。
    play.reg.Contribute(kNavMoverPoint, kFirst);
    const int before = FakeMover::calls;
    play.Step(5);
    CHECK(FakeMover::lowCalls == 5 && FakeMover::calls == before);
}

RM_TEST(NavFeedsGiveTheAgentValues) {
    NavPlay play;
    navigation_x_animation::RegisterRuntime(play.reg);
    CHECK(play.reg.Contributions<game_x_animation::ParamFeedInfo>(game_x_animation::kParamFeedPoint).size() == 7);
    CHECK(navigation_x_animation::AgentSpeed(play.scene, play.agent) == 0);  // (Play の前: 0)
    play.Step(1);
    NavWorldOf(play.scene).SetDestination(play.agent, {-5, 0, 8});  // +Z へ
    play.Step(60);
    CHECK(navigation_x_animation::AgentSpeed(play.scene, play.agent) > 2.f);
    CHECK(navigation_x_animation::AgentDesiredSpeed(play.scene, play.agent) > 2.f);
    CHECK(navigation_x_animation::AgentMoveY(play.scene, play.agent) > 2.f);  // 体は進む向きを向く: 前へ
    CHECK(std::fabs(navigation_x_animation::AgentMoveX(play.scene, play.agent)) < 0.5f);
    CHECK(std::fabs(navigation_x_animation::AgentTurn(play.scene, play.agent)) < 20.f);
    CHECK(navigation_x_animation::AgentRemaining(play.scene, play.agent) > 0);
    play.Step(60 * 6);
    CHECK(navigation_x_animation::AgentArrived(play.scene, play.agent) == 1.f);
    CHECK(navigation_x_animation::AgentSpeed(play.scene, play.agent) < 0.5f);
}

RM_TEST(NavBodyFromTheCharacter) {
    RuntimeRegistry reg;
    navigation_x_physics::RegisterRuntime(reg);
    const auto bodies = reg.Contributions<NavBodyInfo>(kNavBodyPoint);
    CHECK(bodies.size() == 1);
    Scene s = NavScene();
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<physics::Character>(), &reflect::TypeOf<NavAgent>()});
    const int id = s.Create("敵");
    AddTo<physics::Character>(s, id).radius = 0.5f;
    NavBody b;
    CHECK(bodies.size() == 1 && bodies[0].item->bodyOf(s, id, b) && Near(b.radius, 0.5f) && Near(b.height, 1.8f));
    const int other = s.Create("箱");
    CHECK(!bodies[0].item->bodyOf(s, other, b));
    // キャラクターのある物は、ナビ × 物理の mover が持つ (order 0)。
    const auto movers = reg.Contributions<NavMoverInfo>(kNavMoverPoint);
    CHECK(movers.size() == 1 && movers[0].item->owns(s, id) && !movers[0].item->owns(s, other) && movers[0].item->order == 0);
}

// --- 段階 4: つなぎの線・扉・ナビの障害物・変わった所だけ焼く (docs/NAVIGATION.md 15 章) ----------------------

RM_TEST(NavLinkCrossesAGap) {
    // 間が 2 m あいた 2 枚の床 (x -10 .. -1 と 1 .. 10)。
    NavInput in;
    AddShape(in, space3d::Shape::Plane, {0.9f, 1, 1}, {-5.5f, 0, 0});
    AddShape(in, space3d::Shape::Plane, {0.9f, 1, 1}, {5.5f, 0, 0});
    NavMesh none;
    CHECK(none.Load(BakeOk(in, Options({-11, -1, -6}, {11, 3, 6})), nullptr));
    CHECK(none.FindPath({-6, 0, 0}, {6, 0, 0}).status == NavPath::Status::Partial);  // 渡れない
    NavLinkInput l;
    l.a = {-1.5f, 0, 0}, l.b = {2.5f, 0, 0};  // (終わりは床の上。区画の境目 x = 1.8 の向こう)
    l.id = 7;
    in.links.push_back(l);
    const NavData d = BakeOk(in, Options({-11, -1, -6}, {11, 3, 6}));
    CHECK(d.links.size() == 1);
    NavMesh mesh;
    CHECK(mesh.Load(d, nullptr));
    CHECK(mesh.Links().size() == 1 && mesh.Links()[0].id == 7);
    CHECK(mesh.FindPath({-6, 0, 0}, {6, 0, 0}).status == NavPath::Status::Found);
    CHECK(mesh.FindPath({6, 0, 0}, {-6, 0, 0}).status == NavPath::Status::Found);  // 両方向
    mesh.SetLinkEnabled(7, false);
    CHECK(mesh.FindPath({-6, 0, 0}, {6, 0, 0}).status == NavPath::Status::Partial);
    mesh.SetLinkEnabled(7, true);
    CHECK(mesh.FindPath({-6, 0, 0}, {6, 0, 0}).status == NavPath::Status::Found);
    // 片方向: 戻れない。
    in.links[0].both = false;
    NavMesh one;
    CHECK(one.Load(BakeOk(in, Options({-11, -1, -6}, {11, 3, 6})), nullptr));
    CHECK(one.FindPath({-6, 0, 0}, {6, 0, 0}).status == NavPath::Status::Found);
    CHECK(one.FindPath({6, 0, 0}, {-6, 0, 0}).status == NavPath::Status::Partial);
}

RM_TEST(NavClosedDoorBlocks) {
    NavInput in;
    Floor(in, 20, 10);
    NavAreaVolume door;  // 奥行きいっぱいの扉 (ふつうのエリア: 柱ごとに別の多角形になる)
    door.outline = {{-1, -6}, {1, -6}, {1, 6}, {-1, 6}};
    door.minY = -1, door.maxY = 2;
    in.volumes.push_back(door);
    NavMesh mesh;
    CHECK(mesh.Load(BakeOk(in, Options({-11, -1, -6}, {11, 3, 6})), nullptr));
    CHECK(mesh.FindPath({-8, 0, 0}, {8, 0, 0}).status == NavPath::Status::Found);
    mesh.SetClosedVolumes({door});
    CHECK(mesh.FindPath({-8, 0, 0}, {8, 0, 0}).status == NavPath::Status::Partial);
    mesh.SetClosedVolumes({});
    CHECK(mesh.FindPath({-8, 0, 0}, {8, 0, 0}).status == NavPath::Status::Found);
    // 焼いた多角形のエリアは、ふつうのまま (柱の印は残らない)。
    std::vector<NavPolygon> polys;
    mesh.PolygonsOf(polys);
    bool allNormal = !polys.empty();
    for (const NavPolygon& p : polys) allNormal = allNormal && p.area == kAreaNormal;
    CHECK(allNormal);
}

RM_TEST(NavPartialRebakeIsTheSameAsAFullBake) {
    NavInput in;
    Floor(in, 20, 20);
    AddShape(in, space3d::Shape::Box, {1, 2, 6}, {-5, 1, -5});
    const BakeOptions o = Options({-11, -1, -11}, {11, 4, 11});
    const NavData first = BakeOk(in, o);
    CHECK(first.tilesX == 2 && first.tilesZ == 2 && first.prints.size() == 4);
    // 何も変えない: 1 つも焼かない。
    BakeOptions again = o;
    again.previous = &first;
    int baked = -1;
    again.bakedTiles = &baked;
    NavFileHead h;
    h.engine = "0.0.0";
    CHECK(WriteNavFile(BakeOk(in, again), h) == WriteNavFile(first, h));
    CHECK(baked == 0);
    // 隅に箱を足す: その区画だけ焼き直し、全部焼いたものと同じバイト。
    AddShape(in, space3d::Shape::Box, {1, 2, 1}, {8, 1, 8});
    const NavData full = BakeOk(in, o);
    const NavData part = BakeOk(in, again);
    CHECK(baked == 1);
    CHECK(WriteNavFile(part, h) == WriteNavFile(full, h));
    CHECK(WriteNavFile(full, h) != WriteNavFile(first, h));
    // 区画の形が違う (細かさを変えた) ときは全部焼く。
    BakeOptions finer = Options({-11, -1, -11}, {11, 4, 11}, 0.25f);
    finer.previous = &first;
    finer.bakedTiles = &baked;
    const NavData f = BakeOk(in, finer);
    CHECK(baked == f.tilesX * f.tilesZ);
}

RM_TEST(NavObstacleCarvesAHole) {
    NavInput in;
    Floor(in, 20, 10);
    BakeOptions o = Options({-11, -1, -6}, {11, 3, 6});
    o.obstacles = true;
    const NavData d = BakeOk(in, o);
    CHECK(d.obstacles);
    // ファイルを往復しても (区画は層で持つ)。
    NavFileHead h;
    const std::string bytes = WriteNavFile(d, h);
    const auto back = ReadNavFile(bytes, nullptr, nullptr);
    CHECK(back.has_value());
    if (!back) return;
    CHECK(back->obstacles && WriteNavFile(*back, h) == bytes);
    NavMesh mesh;
    CHECK(mesh.Load(*back, nullptr));
    CHECK(mesh.HasObstacles());
    auto settle = [&] {
        for (int i = 0; i < 64 && mesh.UpdateObstacles(1.f / 60, 4); ++i) {
        }
    };
    const NavPath straight = mesh.FindPath({-8, 0, 0}, {8, 0, 0});
    CHECK(straight.status == NavPath::Status::Found && straight.length < 16.5f);
    // 真ん中の小さな箱: よけて回る。
    NavMesh::Obstacle small;
    small.box = true, small.center = {0, 1, 0}, small.half = {0.5f, 1, 1.5f};
    const uint32_t a = mesh.AddObstacle(small);
    CHECK(a != 0);
    settle();
    const NavPath around = mesh.FindPath({-8, 0, 0}, {8, 0, 0});
    CHECK(around.status == NavPath::Status::Found && around.length > 16.2f);
    // 奥行きいっぱいの箱: 渡れない。消すと元どおり。
    NavMesh::Obstacle wall;
    wall.box = true, wall.center = {0, 1, 0}, wall.half = {0.5f, 1, 6};
    const uint32_t b = mesh.AddObstacle(wall);
    settle();
    CHECK(mesh.FindPath({-8, 0, 0}, {8, 0, 0}).status == NavPath::Status::Partial);
    mesh.RemoveObstacle(b);
    mesh.RemoveObstacle(a);
    settle();
    const NavPath again = mesh.FindPath({-8, 0, 0}, {8, 0, 0});
    CHECK(again.status == NavPath::Status::Found && again.length < 16.5f);
    // 障害物を使わない焼いた物には足せない。
    NavMesh plain;
    CHECK(plain.Load(BakeOk(in, Options({-11, -1, -6}, {11, 3, 6})), nullptr));
    CHECK(!plain.HasObstacles() && plain.AddObstacle(small) == 0);
}

RM_TEST(NavLinkFileRoundTrip) {
    NavInput in;
    AddShape(in, space3d::Shape::Plane, {0.9f, 1, 1}, {-5.5f, 0, 0});
    AddShape(in, space3d::Shape::Plane, {0.9f, 1, 1}, {5.5f, 0, 0});
    NavLinkInput l;
    l.a = {-1.5f, 0, 1}, l.b = {2.5f, 0, -1}, l.radius = 0.7f, l.both = false, l.area = 1, l.id = 42;
    in.links.push_back(l);
    for (const bool obstacles : {false, true}) {
        BakeOptions o = Options({-11, -1, -6}, {11, 3, 6});
        o.obstacles = obstacles;
        const NavData d = BakeOk(in, o);
        NavFileHead h;
        const std::string bytes = WriteNavFile(d, h);
        const auto back = ReadNavFile(bytes, nullptr, nullptr);
        CHECK(back.has_value());
        if (!back) continue;
        CHECK(back->links == d.links && back->prints == d.prints && back->tileCells == d.tileCells);
        CHECK(WriteNavFile(*back, h) == bytes);
        NavMesh mesh;
        CHECK(mesh.Load(*back, nullptr));
        CHECK(mesh.FindPath({-6, 0, 0}, {6, 0, 0}).status == NavPath::Status::Found);  // 層から作っても線はつながる
    }
}

RM_TEST(NavJumpLiftIsAnArc) {
    CHECK(Near(JumpLift(2, 0), 0) && Near(JumpLift(2, 1), 0));
    CHECK(Near(JumpLift(2, 0.5f), 2));
    CHECK(JumpLift(2, 0.25f) > 1 && JumpLift(2, 0.25f) < 2);
    CHECK(Near(JumpLift(2, -1), 0) && Near(JumpLift(2, 3), 0));
}

namespace {

// 間のあいた 2 枚の床とつなぎの線 1 本のシーンを焼いて再生する。
struct LinkPlay {
    Scene scene = NavScene();
    std::string baked;
    game_production::AssetAccess assets;
    RuntimeRegistry reg;
    std::vector<game_production::SystemEvent> events;
    int agent = 0, link = 0, door = 0, volume = 0;

    LinkPlay(NavLinkMove move, bool withDoor = false) {
        scene.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::MeshRenderer>(), &reflect::TypeOf<NavMeshVolume>(),
                                 &reflect::TypeOf<NavArea>(), &reflect::TypeOf<NavAgent>(), &reflect::TypeOf<NavLink>(), &reflect::TypeOf<NavObstacle>()});
        PutShape(scene, "床 1", game_x_3d::MeshShape::Plane, {-5.5f, 0, 0}, {0.9f, 1, 1});
        PutShape(scene, "床 2", game_x_3d::MeshShape::Plane, {5.5f, 0, 0}, {0.9f, 1, 1});
        volume = scene.Create("1階");
        AddTo<space3d::Transform>(scene, volume).position = {0, 1, 0};
        AddTo<NavMeshVolume>(scene, volume).size = {22, 6, 12};
        link = scene.Create("橋");
        AddTo<space3d::Transform>(scene, link).position = {-1.5f, 0, 0};
        NavLink& l = AddTo<NavLink>(scene, link);
        l.end = {4, 0, 0};
        l.move = move;
        l.jumpHeight = 2;
        if (withDoor) {
            door = scene.Create("扉");
            AddTo<space3d::Transform>(scene, door).position = {-5, 0, 0};
            NavArea& a = AddTo<NavArea>(scene, door);
            a.size = {1, 2, 12};
            a.area = "0";
        }
        navigation_x_3d::RegisterRuntime(reg);
        game_x_navigation::RegisterRuntime(reg);
        const Worlds worlds = WorldsOf(scene);
        const auto v = FindVolume(scene, worlds, volume);
        NavInput in;
        CollectInput(scene, worlds, *v, SourcesOf(reg), nullptr, {}, in);
        navigation::BakeOptions o;
        o.bounds = v->bounds;
        o.agent = AgentOf(scene.Setting<NavSettings>()->agentTypes.front());
        NavData d;
        navigation::Bake(in, o, {}, nullptr, d, nullptr);
        baked = WriteNavFile(d, {});
        static_cast<NavMeshVolume*>(scene.Find(volume)->FindComponent(reflect::TypeOf<NavMeshVolume>().name)->value.Get())->baked =
            AssetRef{"00000000000000000000000000000abd"};
        std::string* b = &baked;
        assets.bytes = [b](const AssetRef& r) -> std::optional<std::string> {
            if (r.guid == "00000000000000000000000000000abd") return *b;
            return std::nullopt;
        };
        agent = scene.Create("敵");
        AddTo<space3d::Transform>(scene, agent).position = {-8, 0.5f, 0};
        AddTo<NavAgent>(scene, agent).speed = 4;
    }
    void Step(int n, float* highest = nullptr) {
        for (int i = 0; i < n; ++i) {
            game_production::SystemContext ctx{scene, 1.f / 60};
            ctx.assets = &assets;
            ctx.events = &events;
            ctx.registry = &reg;
            RunNavigation(ctx);
            if (highest) *highest = std::max(*highest, Position().y);
        }
    }
    Vec3 Position() {
        return static_cast<space3d::Transform*>(scene.Find(agent)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get())->position;
    }
    int Count(const char* name) const {
        int n = 0;
        for (const auto& e : events) n += e.name == name ? 1 : 0;
        return n;
    }
};

}  // namespace

RM_TEST(NavWorldWalksAndJumpsOverTheLink) {
    for (const NavLinkMove move : {NavLinkMove::Walk, NavLinkMove::Jump}) {
        LinkPlay play(move);
        play.Step(1);
        NavWorldOf(play.scene).SetDestination(play.agent, {8, 0, 0});
        float highest = -100;
        play.Step(60 * 8, &highest);
        CHECK(Near(play.Position().x, 8, 0.4f) && Near(play.Position().z, 0, 0.4f));
        CHECK(play.Count(kNavArrivedEvent) == 1);
        if (move == NavLinkMove::Jump) {
            CHECK(highest > 0.8f);  // 放物線 (跳ぶ高さ 2 m)
        } else {
            CHECK(highest < 0.3f);
        }
    }
    // 線を切ると渡れない (行き先の手前まで)。
    LinkPlay play(NavLinkMove::Walk);
    play.Step(1);
    CHECK(NavWorld::SetLinkEnabled(play.scene, play.link, false));
    NavWorldOf(play.scene).SetDestination(play.agent, {8, 0, 0});
    play.Step(60 * 8);
    CHECK(play.Position().x < 0);
}

RM_TEST(NavScriptLinkWaitsForCompleteLink) {
    LinkPlay play(NavLinkMove::Script);
    play.Step(1);
    NavWorldOf(play.scene).SetDestination(play.agent, {8, 0, 0});
    play.Step(60 * 4);
    CHECK(play.Count(kNavLinkEvent) == 1);
    for (const auto& e : play.events) {
        if (e.name == kNavLinkEvent) CHECK(e.target == play.agent && e.entity == play.link && e.text == "橋");
    }
    const NavWorld::Agent* a = FindNavWorld(play.scene)->FindAgent(play.agent);
    CHECK(a && a->waitingLink == static_cast<uint32_t>(play.link));
    const float x = play.Position().x;
    CHECK(x < -1 && x > -4);  // 線の始めの手前で待つ
    play.Step(60);
    CHECK(Near(play.Position().x, x, 0.05f) && play.Count(kNavLinkEvent) == 1);  // 待ち続ける (知らせは 1 回)
    // スクリプトが渡し終えたと言う (API 版 2)。
    const auto& part = game_x_navigation::ScriptNavPart2();
    CHECK(std::string_view(part.name) == RM_PART_NAV && part.version == RM_PART_NAV_VERSION2);
    const auto* api = static_cast<const RmNavApi2*>(part.table);
    game_production::ScriptWorld sw;
    sw.scene = &play.scene;
    CHECK(api->completeLink(&sw, 99999) == 0);
    CHECK(api->completeLink(&sw, static_cast<uint64_t>(play.agent)) == 1);
    CHECK(play.Position().x > 1);  // 終わりへ移った
    play.Step(60 * 4);
    CHECK(Near(play.Position().x, 8, 0.4f) && play.Count(kNavArrivedEvent) == 1);
    CHECK(api->v1.stop(&sw, static_cast<uint64_t>(play.agent)) == 1);  // 版 1 の物も使える
    CHECK(api->setLinkEnabled(&sw, static_cast<uint64_t>(play.link), 0) == 1);
    CHECK(api->setLinkEnabled(&sw, static_cast<uint64_t>(play.agent), 0) == 0);  // 線ではない
}

RM_TEST(NavWorldDoorOpensAndCloses) {
    LinkPlay play(NavLinkMove::Walk, true);
    play.Step(1);
    const auto* api = static_cast<const RmNavApi2*>(game_x_navigation::ScriptNavPart2().table);
    game_production::ScriptWorld sw;
    sw.scene = &play.scene;
    CHECK(api->setAreaClosed(&sw, static_cast<uint64_t>(play.door), 1) == 1);
    CHECK(api->setAreaClosed(&sw, static_cast<uint64_t>(play.link), 1) == 0);  // エリアではない
    NavWorldOf(play.scene).SetDestination(play.agent, {8, 0, 0});
    play.Step(60 * 4);
    CHECK(play.Position().x < -5);  // 扉の手前
    CHECK(api->setAreaClosed(&sw, static_cast<uint64_t>(play.door), 0) == 1);
    NavWorldOf(play.scene).SetDestination(play.agent, {8, 0, 0});
    play.Step(60 * 8);
    CHECK(Near(play.Position().x, 8, 0.4f));
}

RM_TEST(NavFingerprintIgnoresDoorsAndLinkSwitches) {
    LinkPlay play(NavLinkMove::Walk, true);
    RuntimeRegistry reg;
    navigation_x_3d::RegisterRuntime(reg);
    const std::vector<const NavSourceInfo*> sources = SourcesOf(reg);
    const NavAgentType& type = play.scene.Setting<NavSettings>()->agentTypes.front();
    auto print = [&] {
        const Worlds w = WorldsOf(play.scene);
        return Fingerprint(play.scene, w, *FindVolume(play.scene, w, play.volume), type, sources, nullptr);
    };
    const uint64_t before = print();
    NavWorld::SetAreaClosed(play.scene, play.door, true);
    NavWorld::SetLinkEnabled(play.scene, play.link, false);
    CHECK(print() == before);  // 焼き直さない
    static_cast<NavLink*>(play.scene.Find(play.link)->FindComponent(reflect::TypeOf<NavLink>().name)->value.Get())->end = {4, 0, 1};
    CHECK(print() != before);  // 線を動かすと古い
    const uint64_t moved = print();
    static_cast<NavMeshVolume*>(play.scene.Find(play.volume)->FindComponent(reflect::TypeOf<NavMeshVolume>().name)->value.Get())->obstacles = true;
    CHECK(print() != moved);
}

// --- 段階 7: ルートモーションで歩く -------------------------------------------------------------------
RM_TEST(NavRootMotionAgentOnlyGivesTheWantedSpeed) {
    NavPlay play;
    auto& c = *static_cast<game_x_navigation::NavAgent*>(play.scene.Find(play.agent)->FindComponent(reflect::TypeOf<game_x_navigation::NavAgent>().name)->value.Get());
    c.rootMotion = true;
    play.Step(1);
    NavWorldOf(play.scene).SetDestination(play.agent, {-5, 0, 8});  // +Z へ
    const Vec3 start = play.Position();
    play.Step(60);
    CHECK(Near(play.Position().x, start.x) && Near(play.Position().z, start.z));  // ナビは位置を書かない
    const NavWorld::Agent* a = FindNavWorld(play.scene)->FindAgent(play.agent);
    CHECK(a && a->view.desired.z > 1.f && a->hasTarget);
    // 向きは欲しい速さの向き (+Z) へ回る。
    const auto rot = [&] { return static_cast<space3d::Transform*>(play.scene.Find(play.agent)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get()); };
    CHECK(std::fabs(rot()->rotation.y) < 20.f);
    // 「向きはナビが回す」を切ると回さない。
    c.rootTurnByNav = false;
    rot()->rotation.y = 90;
    play.Step(30);
    CHECK(Near(rot()->rotation.y, 90));
    // アニメーションが動かした分 (ここでは手で) は、道を保って読む。
    rot()->position.z += 1;
    play.Step(1);
    a = FindNavWorld(play.scene)->FindAgent(play.agent);
    CHECK(a && Near(a->view.position.z, rot()->position.z, 0.1f) && a->hasTarget);
}

RM_TEST(NavAnimatorPaceMatchesTheSpeed) {
    CHECK(game_x_animation::PaceFor(2.f, 1.f) == 2.f);
    CHECK(game_x_animation::PaceFor(0.5f, 1.f) == 0.5f);
    CHECK(game_x_animation::PaceFor(10.f, 1.f) == 3.f);
    CHECK(game_x_animation::PaceFor(0.2f, 1.f) == 0.25f);
    CHECK(game_x_animation::PaceFor(0.f, 1.f) == 1.f && game_x_animation::PaceFor(2.f, 0.f) == 1.f);
}

// --- 段階 7: 自動のつなぎの線 ---------------------------------------------------------------------------
RM_TEST(NavAutoLinksDropDownButNotUp) {
    // 上の段 (y = 2。x -10 .. 0) と下の床 (y = 0。x 0 .. 10)。
    NavInput in;
    AddShape(in, space3d::Shape::Box, {10, 2, 10}, {-5, 1, 0});
    AddShape(in, space3d::Shape::Plane, {1, 1, 1}, {5, 0, 0});
    BakeOptions o = Options({-11, -1, -6}, {11, 5, 6});
    NavMesh none;
    CHECK(none.Load(BakeOk(in, o), nullptr));
    CHECK(none.FindPath({-5, 2, 0}, {5, 0, 0}).status != NavPath::Status::Found);
    o.autoDrop = 3;
    const NavData d = BakeOk(in, o);
    CHECK(!d.links.empty());
    for (const NavLinkInput& l : d.links) CHECK((l.id & kAutoLinkBit) && !l.both);
    NavMesh mesh;
    CHECK(mesh.Load(d, nullptr));
    CHECK(mesh.FindPath({-5, 2, 0}, {5, 0, 0}).status == NavPath::Status::Found);
    CHECK(mesh.FindPath({5, 0, 0}, {-5, 2, 0}).status != NavPath::Status::Found);
    o.autoDrop = 1;  // 段より低い: 作らない
    CHECK(BakeOk(in, o).links.empty());
}

RM_TEST(NavAutoLinksJumpTheGap) {
    NavInput in;  // 間 1.2 m の 2 枚の床
    AddShape(in, space3d::Shape::Plane, {0.9f, 1, 1}, {-5.1f, 0, 0});
    AddShape(in, space3d::Shape::Plane, {0.9f, 1, 1}, {5.1f, 0, 0});
    BakeOptions o = Options({-11, -1, -6}, {11, 3, 6});
    o.autoGap = 2;
    const NavData d = BakeOk(in, o);
    CHECK(!d.links.empty());
    NavMesh mesh;
    CHECK(mesh.Load(d, nullptr));
    CHECK(mesh.FindPath({-5, 0, 0}, {5, 0, 0}).status == NavPath::Status::Found);
    CHECK(mesh.FindPath({5, 0, 0}, {-5, 0, 0}).status == NavPath::Status::Found);
    o.autoGap = 0.5f;  // すき間より短い: 作らない
    CHECK(BakeOk(in, o).links.empty());
}

// --- 段階 7: 横から見る足場 -----------------------------------------------------------------------------
namespace {

std::vector<Vec2> Rect2(float x0, float y0, float x1, float y1) { return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}; }

bool Has(const std::vector<SideStep>& path, SideMove move) {
    for (const SideStep& s : path) {
        if (s.move == move) return true;
    }
    return false;
}

}  // namespace

RM_TEST(NavSideWalksJumpsAndFalls) {
    // 床 (y 0 .. 1。x 0 .. 20、7 .. 9 は穴) と、右の高い足場 (x 13 .. 17、上が y 3)。
    std::vector<std::vector<Vec2>> solids = {Rect2(0, 0, 7, 1), Rect2(9, 0, 20, 1), Rect2(13, 2, 17, 3)};
    SideParams p;
    p.radius = 0.3f, p.height = 1.f, p.jumpHeight = 2.5f, p.jumpDistance = 3.f, p.dropHeight = 6;
    const SideGraph g = SideGraph::Build(solids, {0, -2}, {20, 8}, p);
    CHECK(g.Nodes() > 20);
    bool ok = false;
    const int left = g.Nearest({1, 1}), right = g.Nearest({11, 1}), up = g.Nearest({15, 3});
    CHECK(Near(g.Node(left).y, 1, 0.01f) && Near(g.Node(up).y, 3, 0.01f));
    // 穴を跳び越える。
    const std::vector<SideStep> across = g.FindPath(left, right, &ok);
    CHECK(ok && Has(across, SideMove::Jump));
    // 上の足場へは跳び上がる。下りは落ちるか跳ぶ。
    const std::vector<SideStep> climb = g.FindPath(right, up, &ok);
    CHECK(ok && Has(climb, SideMove::Jump));
    const std::vector<SideStep> down = g.FindPath(up, right, &ok);
    CHECK(ok && (Has(down, SideMove::Fall) || Has(down, SideMove::Jump)));
    // 跳べる高さより高い足場へは行けない (下りはできる)。
    p.jumpHeight = 1.f;
    const SideGraph low = SideGraph::Build(solids, {0, -2}, {20, 8}, p);
    low.FindPath(low.Nearest({11, 1}), low.Nearest({15, 3}), &ok);
    CHECK(!ok);
    low.FindPath(low.Nearest({15, 3}), low.Nearest({11, 1}), &ok);
    CHECK(ok);
}

RM_TEST(NavSideNeedsHeadroomAndKeepsFromWalls) {
    // 天井の低い通り道 (高さ 0.75) は、背 1 の体は通れない。
    std::vector<std::vector<Vec2>> solids = {Rect2(0, 0, 12, 1), Rect2(5, 1.75f, 7, 8)};
    SideParams p;
    p.jumpHeight = 1, p.jumpDistance = 1;
    const SideGraph g = SideGraph::Build(solids, {0, 0}, {12, 8}, p);
    bool ok = true;
    g.FindPath(g.Nearest({1, 1}), g.Nearest({10, 1}), &ok);
    CHECK(!ok);
    p.height = 0.5f;
    const SideGraph small = SideGraph::Build(solids, {0, 0}, {12, 8}, p);
    small.FindPath(small.Nearest({1, 1}), small.Nearest({10, 1}), &ok);
    CHECK(ok);
    CHECK(Near(SideArc({0, 0}, {2, 0}, 1, 0.5f).y, 1));
}

RM_TEST(NavSideWalksUpStepsAndSlopes) {
    // 1 段 (0.25) の段差: 段差のすぐ手前にも立てて、跳ばずに歩いて上る。
    std::vector<std::vector<Vec2>> solids = {Rect2(0, 0, 20, 1), Rect2(10, 1, 20, 1.25f)};
    SideParams p;
    const SideGraph g = SideGraph::Build(solids, {0, 0}, {20, 6}, p);
    CHECK(Near(g.Node(g.Nearest({9.9f, 1})).x, 9.875f, 0.01f));
    bool ok = false;
    std::vector<SideStep> path = g.FindPath(g.Nearest({5, 1}), g.Nearest({15, 1.25f}), &ok);
    CHECK(ok && !Has(path, SideMove::Jump) && !Has(path, SideMove::Fall));
    // 太い体で 2 列ごとに 1 段の坂: 次の次の段に体が当たって立てない列があっても、歩いてつながる。
    solids = {Rect2(0, 0, 20, 1), Rect2(10, 1, 20, 1.25f), Rect2(10.5f, 1.25f, 20, 1.5f), Rect2(11, 1.5f, 20, 1.75f), Rect2(11.5f, 1.75f, 20, 2)};
    p.radius = 0.8f;
    const SideGraph wide = SideGraph::Build(solids, {0, 0}, {20, 6}, p);
    path = wide.FindPath(wide.Nearest({5, 1}), wide.Nearest({15, 2}), &ok);
    CHECK(ok && !Has(path, SideMove::Jump) && !Has(path, SideMove::Fall));
    // 細い体でも、1 マスの高い壁の向こうへは歩いて抜けない。
    solids = {Rect2(0, 0, 20, 1), Rect2(10, 1, 10.25f, 5)};
    p.radius = 0.05f, p.jumpHeight = 1;
    const SideGraph wall = SideGraph::Build(solids, {0, 0}, {20, 6}, p);
    wall.FindPath(wall.Nearest({5, 1}), wall.Nearest({15, 1}), &ok);
    CHECK(!ok);
}

// --- 横から見るナビの残り ①: すり抜け床・一方通行の壁 (docs/NAVIGATION.md 18 章) ------------------------------
namespace {

SideSolid OneWay(std::vector<Vec2> outline, Vec2 up) { return {std::move(outline), up}; }

}  // namespace

RM_TEST(NavSideStandsOnOneWayJumpsUpThroughAndDropsDown) {
    // 床 (y 0 .. 1) と、真ん中の上にすり抜け床 (x 8 .. 12、上が y 3)。
    SideInput in;
    in.solids = {{Rect2(0, 0, 20, 1), {0, 0}}, OneWay(Rect2(8, 2.75f, 12, 3), {0, 1})};
    SideParams p;
    const SideGraph g = SideGraph::Build(in, {0, -2}, {20, 8}, p);
    const int top = g.Nearest({10, 3}), below = g.Nearest({10, 1});
    CHECK(Near(g.Node(top).y, 3, 0.01f) && g.OnOneWay(top));
    CHECK(Near(g.Node(below).y, 1, 0.01f) && !g.OnOneWay(below));
    bool ok = false;
    // 真下から跳んで、床を下から抜けて上に乗る (端へ回らない)。
    std::vector<SideStep> up = g.FindPath(below, top, &ok);
    CHECK(ok && up.size() == 1 && up[0].move == SideMove::Jump);
    // 上から真下へ降りる。
    std::vector<SideStep> down = g.FindPath(top, below, &ok);
    CHECK(ok && down.size() == 1 && down[0].move == SideMove::Drop);
    // 同じ形が固いと: 真下からは跳べず (端から回る)、降りるも無い。
    const SideGraph firm = SideGraph::Build(std::vector<std::vector<Vec2>>{Rect2(0, 0, 20, 1), Rect2(8, 2.75f, 12, 3)}, {0, -2}, {20, 8}, p);
    up = firm.FindPath(firm.Nearest({10, 1}), firm.Nearest({10, 3}), &ok);
    CHECK(ok && !up.empty());
    for (const SideStep& s : up) CHECK(s.move != SideMove::Jump || std::fabs(s.to.x - 10) > 1.5f);
    down = firm.FindPath(firm.Nearest({10, 3}), firm.Nearest({10, 1}), &ok);
    CHECK(ok && !Has(down, SideMove::Drop));
}

RM_TEST(NavSideWalksUnderALowOneWayFloor) {
    // 低いすり抜け床 (床の上 0.5) の下は、固い天井と違って頭が抜けるので歩ける。
    SideInput in;
    in.solids = {{Rect2(0, 0, 20, 1), {0, 0}}, OneWay(Rect2(6, 1.5f, 14, 1.75f), {0, 1})};
    SideParams p;
    p.jumpHeight = 0.2f;
    const SideGraph g = SideGraph::Build(in, {0, 0}, {20, 8}, p);
    bool ok = false;
    const std::vector<SideStep> path = g.FindPath(g.Nearest({2, 1}), g.Nearest({18, 1}), &ok);
    CHECK(ok && !Has(path, SideMove::Jump));
    in.solids[1].oneWayUp = {0, 0};
    const SideGraph firm = SideGraph::Build(in, {0, 0}, {20, 8}, p);
    firm.FindPath(firm.Nearest({2, 1}), firm.Nearest({18, 1}), &ok);
    CHECK(!ok);
}

RM_TEST(NavSideOneWayWallLetsThroughOneSide) {
    // 高い一方通行の壁 (左から来た物を止める): 右から左へは歩いて抜け、左から右へは行けない。
    SideInput in;
    in.solids = {{Rect2(0, 0, 20, 1), {0, 0}}, OneWay(Rect2(10, 1, 10.5f, 6), {-1, 0})};
    SideParams p;
    const SideGraph g = SideGraph::Build(in, {0, 0}, {20, 8}, p);
    bool ok = false;
    const std::vector<SideStep> back = g.FindPath(g.Nearest({15, 1}), g.Nearest({5, 1}), &ok);
    CHECK(ok && !Has(back, SideMove::Jump));
    g.FindPath(g.Nearest({5, 1}), g.Nearest({15, 1}), &ok);
    CHECK(!ok);
    // 向きを逆にすると逆。
    in.solids[1].oneWayUp = {1, 0};
    const SideGraph other = SideGraph::Build(in, {0, 0}, {20, 8}, p);
    other.FindPath(other.Nearest({5, 1}), other.Nearest({15, 1}), &ok);
    CHECK(ok);
    other.FindPath(other.Nearest({15, 1}), other.Nearest({5, 1}), &ok);
    CHECK(!ok);
}

RM_TEST(NavSideDownFacingOneWayIsACeilingOnlyFromBelow) {
    // 下向き (下から来た物を止める): 上の足場から落ちて抜けられるが、下から跳んでは抜けられない。立てない。
    SideInput in;
    in.solids = {{Rect2(0, 0, 20, 1), {0, 0}}, {Rect2(0, 4, 8, 4.25f), {0, 0}}, OneWay(Rect2(8, 2.5f, 20, 2.75f), {0, -1})};
    SideParams p;
    p.jumpHeight = 3.5f, p.jumpDistance = 4;
    const SideGraph g = SideGraph::Build(in, {0, 0}, {20, 8}, p);
    CHECK(!g.OnOneWay(g.Nearest({14, 2.75f})) && Near(g.Node(g.Nearest({14, 2.75f})).y, 1, 0.01f));
    bool ok = false;
    // 高い足場 (左、y 4.25) から右へ: 落ちて下向きの形を抜けて床へ。
    g.FindPath(g.Nearest({4, 4.25f}), g.Nearest({14, 1}), &ok);
    CHECK(ok);
    // 下向きの形が床の上を全部ふさぐと、床から高い足場へは頭が当たって跳べない。
    in.solids[2].outline = Rect2(0, 2.5f, 20, 2.75f);
    const SideGraph roof = SideGraph::Build(in, {0, 0}, {20, 8}, p);
    roof.FindPath(roof.Nearest({14, 1}), roof.Nearest({4, 4.25f}), &ok);
    CHECK(!ok);
}

// --- ② はしご -------------------------------------------------------------------------------------------
namespace {

int Count(const std::vector<SideStep>& path, SideMove move) {
    int n = 0;
    for (const SideStep& s : path) n += s.move == move ? 1 : 0;
    return n;
}

}  // namespace

RM_TEST(NavSideClimbsALadderBesideALedge) {
    // 床 (y 0 .. 1) と、左の高い足場 (x 0 .. 8、上が y 5)。足場の右のはしご (x 8 .. 9、y 1 .. 5)。跳んでは届かない。
    SideInput in;
    in.solids = {{Rect2(0, 0, 20, 1), {0, 0}}, {Rect2(0, 4.75f, 8, 5), {0, 0}}};
    SideParams p;
    p.jumpHeight = 1;
    bool ok = true;
    const SideGraph none = SideGraph::Build(in, {0, 0}, {20, 8}, p);
    none.FindPath(none.Nearest({14, 1}), none.Nearest({4, 5}), &ok);
    CHECK(!ok);
    in.ladders = {Rect2(8, 1, 9, 5)};
    const SideGraph g = SideGraph::Build(in, {0, 0}, {20, 8}, p);
    const std::vector<SideStep> up = g.FindPath(g.Nearest({14, 1}), g.Nearest({4, 5}), &ok);
    CHECK(ok && Count(up, SideMove::Climb) == 1);
    for (const SideStep& s : up) {
        if (s.move == SideMove::Climb) CHECK(Near(s.ladderX, 8.5f) && Near(s.to.y, 5, 0.01f));
    }
    const std::vector<SideStep> down = g.FindPath(g.Nearest({4, 5}), g.Nearest({14, 1}), &ok);
    CHECK(ok && !down.empty());
    // 折れ線: はしごの X へ、縦に、次の点へ。
    std::vector<Vec2> line;
    SideStepPoints({7.6f, 1}, {{7.875f, 5}, SideMove::Climb, 0, 8.5f}, line);
    CHECK(line.size() == 3 && Near(line[0].x, 8.5f) && Near(line[0].y, 1) && Near(line[1].y, 5) && Near(line[2].x, 7.875f));
}

RM_TEST(NavSideClimbsThroughAOneWayFloorButNotASolidOne) {
    // 床・途中のすり抜け床 (y 3)・上の足場 (左、上が y 6)。はしご (x 8 .. 9、y 1 .. 6) は途中の床を貫く。
    SideInput in;
    in.solids = {{Rect2(0, 0, 20, 1), {0, 0}}, OneWay(Rect2(6, 2.75f, 12, 3), {0, 1}), {Rect2(0, 5.75f, 8, 6), {0, 0}}};
    in.ladders = {Rect2(8, 1, 9, 6)};
    SideParams p;
    p.jumpHeight = 1;
    const SideGraph g = SideGraph::Build(in, {0, 0}, {20, 8}, p);
    bool ok = false;
    // 床から上まで、途中で離さずに 1 回で。
    const std::vector<SideStep> up = g.FindPath(g.Nearest({16, 1}), g.Nearest({3, 6}), &ok);
    CHECK(ok && Count(up, SideMove::Climb) == 1);
    // 途中のすり抜け床へも登れる。
    g.FindPath(g.Nearest({16, 1}), g.Nearest({11, 3}), &ok);
    CHECK(ok);
    // 途中の床が固いと、その上へは抜けられない。
    in.solids[1].oneWayUp = {0, 0};
    const SideGraph firm = SideGraph::Build(in, {0, 0}, {20, 8}, p);
    firm.FindPath(firm.Nearest({16, 1}), firm.Nearest({3, 6}), &ok);
    CHECK(!ok);
}

// --- ③ 坂 -----------------------------------------------------------------------------------------------
RM_TEST(NavSideFeetFollowASlope) {
    // 床 (上が y 1)・45 度の坂 (x 8 .. 12)・高い台 (上が y 5) を 1 つの形で。
    const std::vector<std::vector<Vec2>> solids = {{{0, 0}, {20, 0}, {20, 5}, {12, 5}, {8, 1}, {0, 1}}};
    SideParams p;
    p.jumpHeight = 0.5f;
    const SideGraph g = SideGraph::Build(solids, {0, 0}, {20, 8}, p);
    // 坂の上の点は、マスの階段ではなく坂の本当の高さ。
    const Vec2 mid = g.Node(g.Nearest({10, 3}));
    CHECK(mid.x > 8.5f && mid.x < 11.5f && Near(mid.y, mid.x - 7, 0.01f));
    bool ok = false;
    std::vector<SideStep> path = g.FindPath(g.Nearest({4, 1}), g.Nearest({16, 5}), &ok);
    CHECK(ok && Count(path, SideMove::Walk) == static_cast<int>(path.size()));
    path = g.FindPath(g.Nearest({16, 5}), g.Nearest({4, 1}), &ok);
    CHECK(ok && Count(path, SideMove::Walk) == static_cast<int>(path.size()));
    // 登れる坂が 30 度: 登れず (跳ぶには高い)、下りは滑る。
    p.maxSlope = 30;
    const SideGraph gentle = SideGraph::Build(solids, {0, 0}, {20, 8}, p);
    gentle.FindPath(gentle.Nearest({4, 1}), gentle.Nearest({16, 5}), &ok);
    CHECK(!ok);
    path = gentle.FindPath(gentle.Nearest({16, 5}), gentle.Nearest({4, 1}), &ok);
    CHECK(ok && Count(path, SideMove::Slide) > 4 && !Has(path, SideMove::Jump) && !Has(path, SideMove::Fall));
    // 段差は坂ではない: 登れる坂が 5 度でも 1 段は歩いて上る。
    p.maxSlope = 5;
    const std::vector<std::vector<Vec2>> step = {Rect2(0, 0, 20, 1), Rect2(10, 1, 20, 1.25f)};
    const SideGraph stairs = SideGraph::Build(step, {0, 0}, {20, 6}, p);
    path = stairs.FindPath(stairs.Nearest({5, 1}), stairs.Nearest({15, 1.25f}), &ok);
    CHECK(ok && Count(path, SideMove::Walk) == static_cast<int>(path.size()));
}

RM_TEST(NavSideSlidesDownASteepSlopeButCannotClimbIt) {
    // 60 度の坂 (台の上 y 5 から床 y 1 へ)。登れる坂 45 度では、下りは滑り、登れない (坂の上で跳び継いでも登らない)。
    const float run = 4.f / std::tan(60.f * 3.14159265f / 180.f);
    const std::vector<std::vector<Vec2>> solids = {{{0, 0}, {20, 0}, {20, 1}, {6 + run, 1}, {6, 5}, {0, 5}}};
    SideParams p;
    p.jumpHeight = 0.6f;
    const SideGraph g = SideGraph::Build(solids, {0, 0}, {20, 8}, p);
    bool ok = false;
    const std::vector<SideStep> down = g.FindPath(g.Nearest({3, 5}), g.Nearest({14, 1}), &ok);
    CHECK(ok && Has(down, SideMove::Slide) && !Has(down, SideMove::Jump) && !Has(down, SideMove::Fall));
    for (const SideStep& s : down) {
        if (s.move == SideMove::Slide) CHECK(s.to.x > 6 && s.to.x < 6 + run + 0.3f);
    }
    g.FindPath(g.Nearest({14, 1}), g.Nearest({3, 5}), &ok);
    CHECK(!ok);
    // 登れる坂を 70 度にすると歩いて登れる。
    p.maxSlope = 70;
    const SideGraph steep = SideGraph::Build(solids, {0, 0}, {20, 8}, p);
    const std::vector<SideStep> up = steep.FindPath(steep.Nearest({14, 1}), steep.Nearest({3, 5}), &ok);
    CHECK(ok && Count(up, SideMove::Walk) == static_cast<int>(up.size()));
}

// --- ④ 動く床 ---------------------------------------------------------------------------------------------
namespace {

// 上の面の真ん中が a から b へまっすぐ通る床 (細かさ 0.25)。
SidePlatform Platform(int id, Vec2 a, Vec2 b, float half) {
    SidePlatform p;
    p.id = id, p.half = half;
    const int n = static_cast<int>(std::ceil(std::hypot(b.x - a.x, b.y - a.y) / 0.25f));
    for (int k = 0; k <= n; ++k) p.track.push_back({a.x + (b.x - a.x) * k / n, a.y + (b.y - a.y) * k / n});
    return p;
}

}  // namespace

RM_TEST(NavSideRidesAMovingPlatformAcrossAPit) {
    // 左の床 (x 0 .. 6) と右の床 (x 14 .. 20)、間は跳べない穴。床 (幅 2) が上の面 y 1 で x 7 .. 13 を行き来する。
    SideInput in;
    in.solids = {{Rect2(0, 0, 6, 1), {0, 0}}, {Rect2(14, 0, 20, 1), {0, 0}}};
    SideParams p;
    bool ok = true;
    const SideGraph none = SideGraph::Build(in, {0, 0}, {20, 8}, p);
    none.FindPath(none.Nearest({2, 1}), none.Nearest({18, 1}), &ok);
    CHECK(!ok);
    in.platforms = {Platform(42, {7, 1}, {13, 1}, 1)};
    const SideGraph g = SideGraph::Build(in, {0, 0}, {20, 8}, p);
    const std::vector<SideStep> across = g.FindPath(g.Nearest({2, 1}), g.Nearest({18, 1}), &ok);
    CHECK(ok && Count(across, SideMove::Ride) == 1);
    for (const SideStep& s : across) {
        if (s.move == SideMove::Ride) CHECK(s.platform == 42 && s.to.x > 14 && s.to.x < 15.5f && Near(s.to.y, 1, 0.01f));
    }
    g.FindPath(g.Nearest({18, 1}), g.Nearest({2, 1}), &ok);
    CHECK(ok);
    CHECK(g.Platform(42) && g.Platform(42)->half == 1 && !g.Platform(7));
    // 乗らない床にすると行けない。
    const int avoid[] = {42};
    g.FindPath(g.Nearest({2, 1}), g.Nearest({18, 1}), &ok, avoid);
    CHECK(!ok);
    // 通る所が足場から遠い (高さが合わない) 床は乗り場ができない。
    in.platforms = {Platform(42, {7, 2}, {13, 2}, 1)};
    const SideGraph high = SideGraph::Build(in, {0, 0}, {20, 8}, p);
    high.FindPath(high.Nearest({2, 1}), high.Nearest({18, 1}), &ok);
    CHECK(!ok);
}

RM_TEST(NavSideRidesAnElevatorUpToALedge) {
    // 床 (上が y 1) と左の高い足場 (x 0 .. 8、上が y 5)。足場の右で床 (幅 1.5) が y 1 .. 5 を上り下りする。
    SideInput in;
    in.solids = {{Rect2(0, 0, 20, 1), {0, 0}}, {Rect2(0, 4.75f, 8, 5), {0, 0}}};
    in.platforms = {Platform(5, {9, 1}, {9, 5}, 0.75f)};
    SideParams p;
    p.jumpHeight = 1;
    const SideGraph g = SideGraph::Build(in, {0, 0}, {20, 8}, p);
    bool ok = false;
    const std::vector<SideStep> up = g.FindPath(g.Nearest({16, 1}), g.Nearest({3, 5}), &ok);
    CHECK(ok && Count(up, SideMove::Ride) == 1);
    const std::vector<SideStep> down = g.FindPath(g.Nearest({3, 5}), g.Nearest({16, 1}), &ok);
    CHECK(ok && !down.empty());
}
