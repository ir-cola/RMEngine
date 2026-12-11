// 動く床に乗せる (docs/PATH.md 7 章) のテスト: 部品「道に沿って動く」の「乗せる」(道 × 物理)。
//   しっかり  上の剛体とキャラクターが床と同じだけ動く (1 回だけ)・回ると向きも回る・床の上にない物は動かない・2D も
//   物理で    上の剛体は摩擦で、キャラクターは立っている物の速さで運ばれる (1 回だけ)
//   なし      上の物は運ばれない (床が下で滑る)
// と、物理の口 (PhysicsWorld::RidersOn・Carry): 上に乗った物だけ・子は除く・キャラクターは横にだけ回す。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/paths/runtime/Id.h"
#include "rm_engine/paths/runtime/PathComponents.h"
#include "rm_engine/paths/runtime/Register.h"
#include "rm_engine/path_x_2d/runtime/Id.h"
#include "rm_engine/path_x_2d/runtime/Register.h"
#include "rm_engine/path_x_3d/runtime/Id.h"
#include "rm_engine/path_x_3d/runtime/Register.h"
#include "rm_engine/path_x_physics/runtime/Id.h"
#include "rm_engine/path_x_physics/runtime/Register.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/physics/runtime/Register.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"

#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

using namespace rm;
using namespace rm::path;
using game_production::Scene;
using game_production::SystemRunner;

namespace {

constexpr float kStep = 1.f / 60;

bool Near(float a, float b, float eps) { return std::fabs(a - b) < eps; }

template <class T>
T& Get(Scene& s, int id) {
    return *static_cast<T*>(s.Find(id)->FindComponent(reflect::TypeOf<T>().name)->value.Get());
}
template <class T>
T& Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return Get<T>(s, id);
}

void Register(RuntimeRegistry& r, const PluginIdLiteral& id, void (*fn)(RuntimeRegistry&)) {
    r.BeginPlugin(id.Id());
    fn(r);
    r.EndPlugin();
}

void RegisterAll(RuntimeRegistry& r) {
    Register(r, physics::kPluginId, &physics::RegisterRuntime);
    Register(r, path::kPluginId, &path::RegisterRuntime);
    Register(r, path_x_3d::kPluginId, &path_x_3d::RegisterRuntime);
    Register(r, path_x_2d::kPluginId, &path_x_2d::RegisterRuntime);
    Register(r, path_x_physics::kPluginId, &path_x_physics::RegisterRuntime);
}

void Types(Scene& s) {
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<physics::Rigidbody>(),
                         &reflect::TypeOf<physics::Collider>(), &reflect::TypeOf<physics::Collider2D>(), &reflect::TypeOf<physics::Character>(),
                         &reflect::TypeOf<Path>(), &reflect::TypeOf<PathFollower>()});
    s.SetSettingTypes({&reflect::TypeOf<physics::PhysicsSettings>()});
}

int Box3(Scene& s, const char* name, Vec3 at, Vec3 size, std::optional<physics::Motion> motion) {
    const int id = s.Create(name);
    Add<space3d::Transform>(s, id).position = at;
    Add<physics::Collider>(s, id).size = size;
    if (motion) Add<physics::Rigidbody>(s, id).motion = *motion;
    return id;
}

Path Line(Vec3 to) {
    Path p;
    p.shape = PathShape::Line;
    p.smooth = false;
    p.points = {PathPoint{{0, 0, 0}}, PathPoint{to}};
    return p;
}

PathFollower Follower(int path, PathCarry carry, PathFacing facing = PathFacing::Keep) {
    PathFollower f;
    f.path.id = static_cast<uint64_t>(path);
    f.speed = 1;
    f.end = PathEnd::Stop;
    f.facing = facing;
    f.carry = carry;
    return f;
}

Vec3 At(Scene& s, int id) { return Get<space3d::Transform>(s, id).position; }

// 3D の前 (+Z) の、横の向きの角度 (ラジアン)。
float Yaw(Scene& s, int id) {
    const Vec3 f = space3d::TransformDirection(game_x_3d::WorldMatrixOf(s, id), {0, 0, 1});
    return std::atan2(f.x, f.z);
}

float AngleBetween(float a, float b) {
    float d = std::fmod(a - b, 2 * std::numbers::pi_v<float>);
    if (d > std::numbers::pi_v<float>) d -= 2 * std::numbers::pi_v<float>;
    if (d < -std::numbers::pi_v<float>) d += 2 * std::numbers::pi_v<float>;
    return std::fabs(d);
}

// 地面 (上が y = 0) と、X へまっすぐ 20 の道の上を 1 m/s で動く床 (4 x 0.2 x 4、上が y = 1.1。キネマティックの剛体) に、
// 箱 (0.5 の立方体) とキャラクターを乗せ、床の外の地面にも箱を置く。
struct Floor {
    RuntimeRegistry registry;
    Scene s;
    SystemRunner runner;
    int floor = 0, onTop = 0, beside = 0, hero = 0;

    explicit Floor(PathCarry carry) {
        RegisterAll(registry);
        Types(s);
        Box3(s, "ground", {0, -0.5f, 0}, {40, 1, 40}, std::nullopt);
        const int rail = s.Create("rail");
        Add<space3d::Transform>(s, rail).position = {0, 1, 0};
        Add<Path>(s, rail) = Line({20, 0, 0});
        floor = Box3(s, "floor", {0, 1, 0}, {4, 0.2f, 4}, physics::Motion::Kinematic);
        Add<PathFollower>(s, floor) = Follower(rail, carry);
        onTop = Box3(s, "onTop", {0.5f, 1.35f, -1}, {0.5f, 0.5f, 0.5f}, physics::Motion::Dynamic);
        beside = Box3(s, "beside", {-4, 0.25f, 0}, {0.5f, 0.5f, 0.5f}, physics::Motion::Dynamic);
        hero = s.Create("hero");
        Add<space3d::Transform>(s, hero).position = {1.5f, 1.1f, 1};
        Add<physics::Character>(s, hero);
        runner.SetSystems(game_production::RegisteredSystems(registry));
        runner.SetRegistry(&registry);
    }
    void Run(int frames) {
        for (int i = 0; i < frames; ++i) runner.Advance(s, kStep, kStep);
    }
};

}  // namespace

RM_TEST(PathCarry_FirmCarriesBoxAndCharacterExactlyOnce) {
    Floor w(PathCarry::Firm);
    w.Run(120);  // 2 秒: 床は 2 進む
    const float moved = At(w.s, w.floor).x;
    CHECK(Near(moved, 2, 0.05f));
    CHECK(Near(At(w.s, w.onTop).x - 0.5f, moved, 0.05f) && Near(At(w.s, w.onTop).y, 1.35f, 0.05f) && Near(At(w.s, w.onTop).z, -1, 0.02f));
    // キャラクターも 1 回だけ (床の速さでも運ばれていたら 2 倍になる)。
    CHECK(Near(At(w.s, w.hero).x - 1.5f, moved, 0.1f) && Near(At(w.s, w.hero).y, 1.1f, 0.05f));
    CHECK(Near(At(w.s, w.beside).x, -4, 0.01f));  // 床の上にない物は動かない
}

RM_TEST(PathCarry_PhysicsCarriesByFrictionAndGroundVelocity) {
    Floor w(PathCarry::Physics);
    w.Run(120);
    const float moved = At(w.s, w.floor).x;
    CHECK(Near(moved, 2, 0.05f));
    // 箱は摩擦で: 動き出しで少し滑る (摩擦 0.5 で 0.2 秒ほど) が、ほとんど一緒に動く。
    const float box = At(w.s, w.onTop).x - 0.5f;
    CHECK(box > moved - 0.3f && box < moved + 0.05f);
    // キャラクターは立っている物の速さで 1 回だけ (物理は 1 フレーム遅れて床を動かす)。
    CHECK(Near(At(w.s, w.hero).x - 1.5f, moved, 0.12f) && Near(At(w.s, w.hero).y, 1.1f, 0.05f));
    CHECK(Near(At(w.s, w.beside).x, -4, 0.01f));
}

RM_TEST(PathCarry_NoneLetsTheFloorSlideUnderneath) {
    Floor w(PathCarry::None);
    w.Run(120);
    CHECK(Near(At(w.s, w.floor).x, 2, 0.05f));
    CHECK(Near(At(w.s, w.onTop).x, 0.5f, 0.1f) && Near(At(w.s, w.onTop).y, 1.35f, 0.05f));
    CHECK(Near(At(w.s, w.hero).x, 1.5f, 0.1f) && Near(At(w.s, w.hero).y, 1.1f, 0.05f));
}

RM_TEST(PathCarry_FirmTurnsRidersWithTheFloor) {
    Floor w(PathCarry::Firm);
    // 床を半径 3 の円の道で、進む向きへ向けて回す (動きながら横に回る)。
    const int ring = w.s.Create("ring");
    Add<space3d::Transform>(w.s, ring).position = {0, 1, 0};
    Path& circle = Add<Path>(w.s, ring);
    circle.shape = PathShape::Circle;
    circle.radius = 3;
    PathFollower& f = Get<PathFollower>(w.s, w.floor);
    f.path.id = static_cast<uint64_t>(ring);
    f.facing = PathFacing::Forward;
    f.speed = 1.5f;
    w.runner.Advance(w.s, 0, 0);  // 置くだけ (物理は進めない)
    // 箱とキャラクターを、床から見た所に置き直す。
    const space3d::Mat4 start = game_x_3d::WorldMatrixOf(w.s, w.floor);
    Get<space3d::Transform>(w.s, w.onTop).position = space3d::TransformPoint(start, {1, 0.35f, 0.5f});
    Get<space3d::Transform>(w.s, w.hero).position = space3d::TransformPoint(start, {-1, 0.1f, -0.5f});
    Get<space3d::Transform>(w.s, w.beside).position = {9, 0.25f, 9};
    const float boxYaw = AngleBetween(Yaw(w.s, w.onTop), Yaw(w.s, w.floor));
    const float heroYaw = AngleBetween(Yaw(w.s, w.hero), Yaw(w.s, w.floor));
    const float floorYaw = Yaw(w.s, w.floor);
    w.Run(90);
    CHECK(AngleBetween(Yaw(w.s, w.floor), floorYaw) > 0.5f);  // 床は横に回った
    const space3d::Mat4 now = game_x_3d::WorldMatrixOf(w.s, w.floor);
    auto local = [&](int id) {
        const Vec3 d = space3d::operator-(At(w.s, id), space3d::TransformPoint(now, {0, 0, 0}));
        return Vec3{space3d::Dot(d, space3d::Normalize(space3d::TransformDirection(now, {1, 0, 0}))), d.y,
                    space3d::Dot(d, space3d::Normalize(space3d::TransformDirection(now, {0, 0, 1})))};
    };
    const Vec3 box = local(w.onTop), hero = local(w.hero);
    CHECK(Near(box.x, 1, 0.05f) && Near(box.y, 0.35f, 0.05f) && Near(box.z, 0.5f, 0.05f));
    CHECK(Near(hero.x, -1, 0.1f) && Near(hero.y, 0.1f, 0.05f) && Near(hero.z, -0.5f, 0.1f));
    // 向きも床と一緒に回る (床との角度が変わらない)。
    CHECK(Near(AngleBetween(Yaw(w.s, w.onTop), Yaw(w.s, w.floor)), boxYaw, 0.05f));
    CHECK(Near(AngleBetween(Yaw(w.s, w.hero), Yaw(w.s, w.floor)), heroYaw, 0.05f));
}

RM_TEST(PathCarry_Firm2DCarriesABox) {
    RuntimeRegistry registry;
    RegisterAll(registry);
    Scene s;
    Types(s);
    auto box2 = [&](const char* name, Vec2 at, Vec2 size, std::optional<physics::Motion> motion) {
        const int id = s.Create(name);
        Add<space2d::Transform2D>(s, id).position = at;
        Add<physics::Collider2D>(s, id).size = size;
        if (motion) Add<physics::Rigidbody>(s, id).motion = *motion;
        return id;
    };
    box2("ground", {0, -0.5f}, {40, 1}, std::nullopt);
    const int rail = s.Create("rail");
    Add<space2d::Transform2D>(s, rail).position = {0, 1};
    Add<Path>(s, rail) = Line({20, 0, 0});
    const int floor = box2("floor", {0, 1}, {4, 0.2f}, physics::Motion::Kinematic);
    Add<PathFollower>(s, floor) = Follower(rail, PathCarry::Firm);
    const int box = box2("box", {0.5f, 1.35f}, {0.5f, 0.5f}, physics::Motion::Dynamic);
    const int beside = box2("beside", {-4, 0.25f}, {0.5f, 0.5f}, physics::Motion::Dynamic);
    SystemRunner runner;
    runner.SetSystems(game_production::RegisteredSystems(registry));
    runner.SetRegistry(&registry);
    for (int i = 0; i < 120; ++i) runner.Advance(s, kStep, kStep);
    const float moved = Get<space2d::Transform2D>(s, floor).position.x;
    CHECK(Near(moved, 2, 0.05f));
    CHECK(Near(Get<space2d::Transform2D>(s, box).position.x - 0.5f, moved, 0.05f) && Near(Get<space2d::Transform2D>(s, box).position.y, 1.35f, 0.05f));
    CHECK(Near(Get<space2d::Transform2D>(s, beside).position.x, -4, 0.01f));
}

RM_TEST(PathCarry_PhysicsRidersOnAndCarry) {
    Scene s;
    Types(s);
    Box3(s, "ground", {0, -0.5f, 0}, {40, 1, 40}, std::nullopt);
    const int floor = Box3(s, "floor", {0, 0.1f, 0}, {4, 0.2f, 4}, physics::Motion::Kinematic);  // 上が 0.2
    const int onTop = Box3(s, "onTop", {1, 0.45f, 1}, {0.5f, 0.5f, 0.5f}, physics::Motion::Dynamic);
    const int side = Box3(s, "side", {2.25f, 0.25f, 0}, {0.5f, 0.5f, 0.5f}, physics::Motion::Dynamic);  // 床の横に触れる
    const int child = Box3(s, "child", {-1, 0.45f, -1}, {0.5f, 0.5f, 0.5f}, physics::Motion::Dynamic);
    s.Find(child)->data.parent = floor;
    Get<space3d::Transform>(s, child).position = {-1, 0.35f, -1};  // (親から見た所)
    const int hero = s.Create("hero");
    Add<space3d::Transform>(s, hero).position = {-1, 0.2f, 1};
    Add<physics::Character>(s, hero);
    physics::PhysicsWorld w;
    for (int i = 0; i < 60; ++i) w.Step(s, kStep, {0, -9.81f, 0}, nullptr, nullptr);
    const std::vector<int> riders = w.RidersOn(s, floor, {0, 1, 0});
    CHECK((riders == std::vector<int>{onTop, hero}));
    CHECK(w.RidersOn(s, side, {0, 1, 0}).empty() && w.RidersOn(s, 999, {0, 1, 0}).empty());
    // 枠ごと Y のまわりに 90 度回して X へ 1: 箱は位置も向きも、キャラクターは位置と横の向きだけ。
    physics::WorldFrame from, to;
    to.origin = {1, 0.1f, 0};
    to.x = {0, 0, -1};
    to.z = {1, 0, 0};
    from.origin = {0, 0.1f, 0};
    const Vec3 boxAt = At(s, onTop);
    CHECK(w.Carry(s, onTop, from, to));
    CHECK(Near(At(s, onTop).x, 1 + 1, 1e-3f) && Near(At(s, onTop).y, boxAt.y, 1e-3f) && Near(At(s, onTop).z, -1, 1e-3f));
    CHECK(AngleBetween(Yaw(s, onTop), std::numbers::pi_v<float> / 2) < 0.02f);
    CHECK(w.Carry(s, hero, from, to));
    CHECK(Near(At(s, hero).x, 1 + 1, 1e-3f) && Near(At(s, hero).z, 1, 1e-3f));
    CHECK(AngleBetween(Yaw(s, hero), std::numbers::pi_v<float> / 2) < 0.02f);
    CHECK(!w.Carry(s, 999, from, to));
}
