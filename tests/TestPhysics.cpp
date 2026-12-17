// プラグイン 物理 (plugins/rm_engine/physics) のテスト: 部品から求める形 (Shapes - 純粋)、
// そして世界 (PhysicsWorld - Jolt): 落ちて止まる、トリガー、OnHit が 1 回、2D の物体が平面に
// とどまる、Play のコピーの世界を捨てる、部品の保存と読み込み。
// さらに、箱 1000 個で 1 ステップにかかる時間 (表示する: プラグインのレポートが出す数)。
// 2026-12-10: 速い物が薄い壁を抜けない (NEXT_DESIGN 12 章)・スクリプト API の残り (版 5)・フック OnCollisionExit / OnFixedUpdate。

#include "Test.h"

#include "rm_engine/game_production/runtime/LocalTime.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/FastMotion.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/physics/runtime/ScriptPhysics.h"
#include "rm_engine/physics/runtime/sdk/RMPhysicsAbi.h"
#include "rm_engine/physics/runtime/Shapes.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <new>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::physics;
using game_production::HookCall;
using game_production::Scene;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }

constexpr float kStep = 1.f / 60.f;
const Vec3 kGravity{0, -9.81f, 0};

const reflect::TypeDesc& T3() { return reflect::TypeOf<space3d::Transform>(); }
const reflect::TypeDesc& T2() { return reflect::TypeOf<space2d::Transform2D>(); }

Scene NewScene() {
    Scene s;
    s.SetComponentTypes({&T3(), &T2(), &reflect::TypeOf<Rigidbody>(), &reflect::TypeOf<Collider>(), &reflect::TypeOf<Collider2D>(),
                         &reflect::TypeOf<Character>()});
    return s;
}

template <class T>
T& Get(Scene& s, int id) {
    return *static_cast<T*>(s.Find(id)->FindComponent(reflect::TypeOf<T>().name)->value.Get());
}

template <class T>
T& Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return Get<T>(s, id);
}

// `at` にある 3D エンティティ。`size` のボックスコライダー付き (物体は、無し = 静的)。
int Box3(Scene& s, const char* name, Vec3 at, Vec3 size, std::optional<Motion> motion) {
    const int id = s.Create(name);
    Add<space3d::Transform>(s, id).position = at;
    Add<Collider>(s, id).size = size;
    if (motion) Add<Rigidbody>(s, id).motion = *motion;
    return id;
}

void Run(PhysicsWorld& w, Scene& s, int steps, std::vector<HookCall>* hooks = nullptr) {
    for (int i = 0; i < steps; ++i) w.Step(s, kStep, kGravity, hooks, nullptr);
}

int Count(const std::vector<HookCall>& hooks, int entity, int hook) {
    return static_cast<int>(std::count_if(hooks.begin(), hooks.end(), [&](const HookCall& h) { return h.entity == entity && h.hook == hook; }));
}

}  // namespace

// --- 形 (純粋) --------------------------------------------------------------------------------

RM_TEST(Physics_Shapes_SizesTakeTheScale) {
    Collider c;
    c.size = {2, 1, 4};
    c.offset = {0, 1, 0};
    ShapeDims d = DimsOf(c, {1, 3, 0.5f});
    CHECK(d.kind == ShapeDims::Kind::Box && Near(d.half.x, 1) && Near(d.half.y, 1.5f) && Near(d.half.z, 1));
    CHECK(Near(d.offset.y, 3));  // オフセットも拡大される
    c.shape = Shape::Sphere;
    c.radius = 0.5f;
    d = DimsOf(c, {1, 4, 2});
    CHECK(d.kind == ShapeDims::Kind::Sphere && Near(d.radius, 2));  // 一番大きい軸
    c.shape = Shape::Cylinder;
    c.radius = 0.5f;
    c.height = 1.f;
    {
        const ShapeDims cyl = DimsOf(c, {2, 3, 1});  // (横は大きいほうの拡大率、高さは Y の拡大率)
        CHECK(cyl.kind == ShapeDims::Kind::Cylinder && Near(cyl.radius, 1.f) && Near(cyl.halfHeight, 1.5f));
        std::vector<Segment> lines;
        Outline(cyl, Pose{}, false, lines);
        CHECK(!lines.empty());
    }
    c.shape = Shape::Capsule;
    c.height = 2;
    d = DimsOf(c, {1, 1, 1});
    CHECK(d.kind == ShapeDims::Kind::Capsule && Near(d.radius, 0.5f) && Near(d.halfHeight, 0.5f));
    c.height = 0.5f;  // 両端より短い: 球
    CHECK(Near(DimsOf(c, {1, 1, 1}).halfHeight, 0));
    // 2D: どの 2D の物体も同じ厚さ。
    Collider2D c2;
    c2.size = {3, 1};
    d = DimsOf(c2, {2, 1, 1});
    CHECK(Near(d.half.x, 3) && Near(d.half.y, 0.5f) && Near(d.half.z, kPlaneHalfDepth));
    // キャラクターのカプセルは足で立つ。
    Character ch;
    ch.radius = 0.5f;
    ch.height = 2;
    d = DimsOf(ch);
    CHECK(Near(d.halfHeight, 0.5f) && Near(d.offset.y, 1));
}

RM_TEST(Physics_Shapes_PoseAndOutline) {
    space3d::Transform t;
    t.position = {1, 2, 3};
    t.rotation = {0, 90, 0};
    t.scale = {2, 2, 2};
    const Pose p = PoseOf(space3d::WorldMatrix(space3d::Mat4{}, t));
    CHECK(Near(p.position.x, 1) && Near(p.position.y, 2) && Near(p.position.z, 3));
    CHECK(Near(p.scale.x, 2) && Near(p.scale.y, 2) && Near(p.scale.z, 2));
    // 回転の列は長さ 1。
    CHECK(Near(std::sqrt(p.turn.m[0][0] * p.turn.m[0][0] + p.turn.m[0][1] * p.turn.m[0][1] + p.turn.m[0][2] * p.turn.m[0][2]), 1));
    // 箱: 辺 12 本。2D の箱: 4 本。
    std::vector<Segment> lines;
    ShapeDims box;
    Outline(box, p, false, lines);
    CHECK(lines.size() == 12);
    lines.clear();
    Outline(box, p, true, lines);
    CHECK(lines.size() == 4);
    // 2D: 角度が戻ってくる。
    space2d::Transform2D t2;
    t2.position = {5, 6};
    t2.rotation = 30;
    const Pose p2 = PoseOf(space2d::WorldMatrix(space2d::Mat3{}, t2));
    CHECK(Near(p2.position.x, 5) && Near(p2.position.y, 6) && Near(p2.position.z, 0));
    CHECK(Near(AngleOf(p2), 30, 1e-2f));
    // 親の下の場所: 動かした親の子も動く。Transform の無いものは親の場所にある。
    Scene s = NewScene();
    const int parent = s.Create("parent");
    Add<space3d::Transform>(s, parent).position = {10, 0, 0};
    const int middle = s.Create("middle", parent);
    const int child = s.Create("child", middle);
    Add<space3d::Transform>(s, child).position = {0, 1, 0};
    EntityPlace a, b, c;
    CHECK(PlaceUnder(*s.Find(parent), nullptr, a));
    CHECK(!PlaceUnder(*s.Find(middle), &a, b));
    CHECK(PlaceUnder(*s.Find(child), &b, c));
    CHECK(Near(c.world3.m[3][0], 10) && Near(c.world3.m[3][1], 1));
}

// --- 世界 (Jolt) -----------------------------------------------------------------------------

RM_TEST(Physics_World_FallsAndRestsOnTheFloor) {
    Scene s = NewScene();
    Box3(s, "floor", {0, -0.5f, 0}, {20, 1, 20}, std::nullopt);  // 静的: 上面は y = 0
    const int box = Box3(s, "box", {0, 5, 0}, {1, 1, 1}, Motion::Dynamic);
    PhysicsWorld w;
    Run(w, s, 30);  // 半秒: 落ちている
    const float midway = Get<space3d::Transform>(s, box).position.y;
    CHECK(midway < 5 && midway > 0.5f);
    Run(w, s, 240);  // さらに 4 秒: 床の上で止まる
    const Vec3 at = Get<space3d::Transform>(s, box).position;
    CHECK(Near(at.y, 0.5f, 0.03f) && Near(at.x, 0, 0.01f) && Near(at.z, 0, 0.01f));
    const auto v = w.Velocity(s, box);
    CHECK(v && std::fabs(v->y) < 0.05f);
    CHECK(w.Bodies() == 2);
    // 重力の倍率が 0: 浮く (新しい値で作り直した物体)。
    Get<space3d::Transform>(s, box).position = {0, 3, 0};
    Get<Rigidbody>(s, box).gravityScale = 0;
    w.SetVelocity(s, box, {0, 0, 0});
    Run(w, s, 60);
    CHECK(Near(Get<space3d::Transform>(s, box).position.y, 3, 0.01f));
}

RM_TEST(Physics_World_TriggerEnterAndExit) {
    Scene s = NewScene();
    const int zone = Box3(s, "zone", {0, 0, 0}, {2, 2, 2}, std::nullopt);
    Get<Collider>(s, zone).trigger = true;
    const int ball = Box3(s, "ball", {-5, 0, 0}, {0.5f, 0.5f, 0.5f}, Motion::Dynamic);
    Get<Rigidbody>(s, ball).gravityScale = 0;
    PhysicsWorld w;
    std::vector<HookCall> all, hooks;
    w.Step(s, kStep, kGravity, &hooks, nullptr);
    CHECK(w.SetVelocity(s, ball, {5, 0, 0}));  // 約 2 秒でゾーンを通り抜ける
    for (int i = 0; i < 180; ++i) {
        hooks.clear();
        w.Step(s, kStep, kGravity, &hooks, nullptr);
        all.insert(all.end(), hooks.begin(), hooks.end());
    }
    CHECK(Get<space3d::Transform>(s, ball).position.x > 3);  // 通り抜けた (止まらない)
    CHECK(Count(all, ball, RM_HOOK_TRIGGER_ENTER) == 1 && Count(all, ball, RM_HOOK_TRIGGER_EXIT) == 1);
    CHECK(Count(all, zone, RM_HOOK_TRIGGER_ENTER) == 1 && Count(all, zone, RM_HOOK_TRIGGER_EXIT) == 1);
    CHECK(Count(all, ball, RM_HOOK_HIT) == 0);
    // 出る前に入る。`other` はもう一方。
    const auto enter = std::find_if(all.begin(), all.end(), [&](const HookCall& h) { return h.entity == ball && h.hook == RM_HOOK_TRIGGER_ENTER; });
    const auto exit = std::find_if(all.begin(), all.end(), [&](const HookCall& h) { return h.entity == ball && h.hook == RM_HOOK_TRIGGER_EXIT; });
    CHECK(enter < exit && enter->other == zone);
}

RM_TEST(Physics_World_HitOnceWhileTouching) {
    Scene s = NewScene();
    const int wall = Box3(s, "wall", {0, 0, 0}, {1, 4, 4}, std::nullopt);
    const int bullet = Box3(s, "bullet", {-3, 0, 0}, {0.2f, 0.2f, 0.2f}, Motion::Dynamic);
    Get<Rigidbody>(s, bullet).gravityScale = 0;
    PhysicsWorld w;
    std::vector<HookCall> all, hooks;
    w.Step(s, kStep, kGravity, &hooks, nullptr);
    w.SetVelocity(s, bullet, {20, 0, 0});
    for (int i = 0; i < 120; ++i) {  // 当たって、壁にもたれて止まる (まだ触れている)
        hooks.clear();
        w.Step(s, kStep, kGravity, &hooks, nullptr);
        all.insert(all.end(), hooks.begin(), hooks.end());
        if (std::fabs(w.Velocity(s, bullet).value_or(Vec3{}).x) > 0.01f) continue;
        w.SetVelocity(s, bullet, {1, 0, 0});  // 押し続ける: 接触は 1 回のまま
    }
    CHECK(Count(all, bullet, RM_HOOK_HIT) == 1);
    CHECK(Count(all, wall, RM_HOOK_HIT) == 1);
    CHECK(Get<space3d::Transform>(s, bullet).position.x < -0.5f);  // 壁で止まった (抜けない)
}

RM_TEST(Physics_World_2DStaysOnThePlane) {
    Scene s = NewScene();
    const int ground = s.Create("ground");
    Add<space2d::Transform2D>(s, ground).position = {0, -1};
    Add<Collider2D>(s, ground).size = {20, 1};
    // 斜面の縁に落ちる箱: 着地で回る - Z まわりだけ。
    const int box = s.Create("box");
    auto& t = Add<space2d::Transform2D>(s, box);
    t.position = {0.4f, 3};
    t.rotation = 20;
    Add<Collider2D>(s, box);
    Add<Rigidbody>(s, box);
    PhysicsWorld w;
    for (int i = 0; i < 240; ++i) {
        w.Step(s, kStep, kGravity, nullptr, nullptr);
        if (i == 0) w.AddForce(s, box, {0, 0, 50}, true);  // 平面の外へ押す: 何も起きない
    }
    const auto v = w.Velocity(s, box);
    CHECK(v && Near(v->z, 0, 1e-4f));
    const auto& at = Get<space2d::Transform2D>(s, box);
    CHECK(at.position.y < 0 && at.position.y > -0.6f);  // 地面の上で止まる (上面は -0.5)
    // 倒れて平らになる (90 の倍数)。
    const float r = std::fmod(std::fabs(at.rotation), 90.f);
    CHECK(r < 1.f || r > 89.f);
}

RM_TEST(Physics_World_PlayCopyIsThrownAway) {
    // Play: コピーが動いて世界を持つ。元は値を保ち、世界は持たない。
    Scene original = NewScene();
    Box3(original, "floor", {0, -0.5f, 0}, {20, 1, 20}, std::nullopt);
    const int box = Box3(original, "box", {0, 5, 0}, {1, 1, 1}, Motion::Dynamic);
    {
        Scene playing = original;
        PhysicsWorld& w = WorldOf(playing);
        for (int i = 0; i < 60; ++i) w.Step(playing, kStep, kGravity, nullptr, nullptr);
        CHECK(Get<space3d::Transform>(playing, box).position.y < 5);
        CHECK(WorldOf(playing).Bodies() == 2);  // 毎回同じ世界
        Scene again = playing;  // コピー (例えば次の Play) は世界無しで始まる
        CHECK(WorldOf(again).Bodies() == 0);
    }  // ■: コピーとその世界は消える
    CHECK(Near(Get<space3d::Transform>(original, box).position.y, 5));
    CHECK(WorldOf(original).Bodies() == 0);
}

RM_TEST(Physics_World_SystemAndRaycast) {
    // システム 物理 は、シーンの重力で固定ステップで動く。
    Scene s = NewScene();
    Box3(s, "floor", {0, -0.5f, 0}, {20, 1, 20}, std::nullopt);
    const int box = Box3(s, "box", {0, 2, 0}, {1, 1, 1}, Motion::Dynamic);
    static const game_production::SystemInfo kPhysics{"物理", game_production::SystemPhase::Fixed, 0, &RunPhysics};
    const game_production::SystemInfo* list[] = {&kPhysics};
    game_production::SystemRunner r;
    r.SetSystems(list);
    // シーン自身の 重力 (シーンの設定): どのシーンにもあり、既定値を持つ。
    s.SetSettingTypes({&reflect::TypeOf<PhysicsSettings>()});
    CHECK(s.Setting<PhysicsSettings>() && Near(s.Setting<PhysicsSettings>()->gravity.y, -9.81f));
    // 重力の無い 1 秒: そのまま - そして眠る (半秒より長く止まっている)。
    s.Setting<PhysicsSettings>()->gravity = {0, 0, 0};
    for (int i = 0; i < 60; ++i) r.Advance(s, kStep, kStep);
    CHECK(Near(Get<space3d::Transform>(s, box).position.y, 2, 1e-3f));
    // また重力: 眠っていた物体が起きて落ちる (半秒で約 1.2 m)。
    s.Setting<PhysicsSettings>()->gravity = kGravity;
    for (int i = 0; i < 30; ++i) r.Advance(s, kStep, kStep);
    CHECK(Get<space3d::Transform>(s, box).position.y < 1.0f);
    // 上から下へのレイは箱に最初に当たる。トリガーには当たらない。
    const int zone = Box3(s, "zone", {0, 8, 0}, {4, 1, 4}, std::nullopt);
    Get<Collider>(s, zone).trigger = true;
    r.Advance(s, kStep, kStep);
    PhysicsWorld& w = WorldOf(s);
    const auto hit = w.Raycast({0, 10, 0}, {0, -1, 0}, 100);
    CHECK(hit && hit->entity == box && hit->normal.y > 0.9f);
    CHECK(!w.Raycast({0, 10, 0}, {0, 1, 0}, 100));
    // スクリプト (Transform) で動かした: 物体はそこへ行く。
    Get<space3d::Transform>(s, box).position = {5, 3, 0};
    r.Advance(s, kStep, kStep);
    CHECK(Near(Get<space3d::Transform>(s, box).position.x, 5, 1e-3f));
}

RM_TEST(Physics_World_CharacterWalksAndStands) {
    Scene s = NewScene();
    Box3(s, "floor", {0, -0.5f, 0}, {40, 1, 40}, std::nullopt);
    const int hero = s.Create("hero");
    Add<space3d::Transform>(s, hero).position = {0, 1, 0};
    Add<Character>(s, hero);
    PhysicsWorld w;
    Run(w, s, 60);
    CHECK(w.Characters() == 1 && w.Grounded(hero));
    CHECK(Near(Get<space3d::Transform>(s, hero).position.y, 0, 0.05f));
    CHECK(w.Move(s, hero, {2, 0, 0}));
    Run(w, s, 60);  // 2 m/s で 1 秒
    CHECK(Near(Get<space3d::Transform>(s, hero).position.x, 2, 0.2f));
    CHECK(w.Jump(s, hero, 5));
    Run(w, s, 10);
    CHECK(!w.Grounded(hero) && Get<space3d::Transform>(s, hero).position.y > 0.3f);
}

// ヒットストップ (game_production の LocalTime.h。NEXT_DESIGN 19-1): 止めた剛体は動かず、止め終わると覚えた速さで続ける。
// キャラクターも動かない。止めていない物はそのまま動く。
RM_TEST(Physics_World_HitStopFreezesAndResumes) {
    Scene s = NewScene();
    const int a = Box3(s, "a", {0, 0, 0}, {1, 1, 1}, Motion::Dynamic);
    const int b = Box3(s, "b", {10, 0, 0}, {1, 1, 1}, Motion::Dynamic);
    Get<Rigidbody>(s, a).gravityScale = 0;
    Get<Rigidbody>(s, b).gravityScale = 0;
    const int hero = s.Create("hero");
    Add<space3d::Transform>(s, hero).position = {0, 0, 20};
    Add<Character>(s, hero).gravityScale = 0;
    PhysicsWorld w;
    Run(w, s, 1);
    CHECK(w.SetVelocity(s, a, {3, 0, 0}) && w.SetVelocity(s, b, {3, 0, 0}) && w.Move(s, hero, {2, 0, 0}));
    Run(w, s, 6);
    game_production::LocalTimes& t = game_production::LocalTimesOf(s);
    t.HitStop(a, 0.25f);
    t.HitStop(hero, 0.25f);
    const float ax = Get<space3d::Transform>(s, a).position.x, bx = Get<space3d::Transform>(s, b).position.x;
    const float hx = Get<space3d::Transform>(s, hero).position.x;
    for (int i = 0; i < 6; ++i) {  // (0.1 秒: まだ止めている)
        w.Step(s, kStep, kGravity, nullptr, nullptr);
        t.Advance(s, kStep);
    }
    CHECK(Near(Get<space3d::Transform>(s, a).position.x, ax, 1e-3f));          // 止めた剛体は動かない
    CHECK(Near(Get<space3d::Transform>(s, hero).position.x, hx, 1e-3f));       // キャラクターも
    CHECK(Near(Get<space3d::Transform>(s, b).position.x, bx + 0.3f, 0.02f));   // 止めていない物は 3 m/s のまま
    for (int i = 0; i < 30; ++i) {  // (止め終わる)
        w.Step(s, kStep, kGravity, nullptr, nullptr);
        t.Advance(s, kStep);
    }
    // 覚えた速さで続ける (Jolt の空気抵抗で少しずつ減る: 止めていた分だけ、止めなかった箱より減っていない)。
    const auto v = w.Velocity(s, a), vb = w.Velocity(s, b);
    CHECK(v && vb && v->x > 2.8f && v->x < 3.001f && v->x > vb->x);
    CHECK(Get<space3d::Transform>(s, a).position.x > ax + 0.2f);
    CHECK(Get<space3d::Transform>(s, hero).position.x > hx + 0.1f);
    CHECK(t.Empty());
}

// 円錐と四角錐のコライダー (2026-11-26): 大きさは拡大率を掛ける、線の数、四角錐の 5 つの角。
RM_TEST(Physics_Shapes_ConeAndPyramid) {
    Collider c;
    c.shape = Shape::Cone;
    c.radius = 0.5f;
    c.height = 1;
    ShapeDims d = DimsOf(c, {2, 3, 1});
    CHECK(d.kind == ShapeDims::Kind::Cone && Near(d.radius, 1) && Near(d.halfHeight, 1.5f));
    std::vector<Segment> lines;
    Outline(d, Pose{}, false, lines);
    CHECK(lines.size() == 32 + 4);  // 底の輪と、先への 4 本
    bool tip = false;
    for (const Segment& l : lines) tip = tip || (Near(l.b.y, 1.5f) && Near(l.b.x, 0) && Near(l.b.z, 0));
    CHECK(tip);
    c.shape = Shape::Pyramid;
    c.size = {2, 1, 4};
    d = DimsOf(c, {1, 2, 1});
    CHECK(d.kind == ShapeDims::Kind::Pyramid && Near(d.half.x, 1) && Near(d.half.y, 1) && Near(d.half.z, 2));
    const std::vector<Vec3> k = PyramidPoints(d);
    CHECK(k.size() == 5 && Near(k[4].y, 1) && Near(k[4].x, 0) && Near(k[0].y, -1) && Near(k[2].x, 1) && Near(k[2].z, 2));
    lines.clear();
    Outline(d, Pose{}, false, lines);
    CHECK(lines.size() == 8);  // 底の 4 辺と、角から先への 4 本
}

static Scene NewMeshScene() {
    Scene s = NewScene();
    std::vector<const reflect::TypeDesc*> types(s.ComponentTypes().begin(), s.ComponentTypes().end());
    types.push_back(&reflect::TypeOf<game_x_3d::MeshRenderer>());
    s.SetComponentTypes(types);
    return s;
}

// メッシュの形に合わせたコライダー (FitCollider): 同じ形はぴったり、違う形は包む大きさ。メッシュの部品は名前で読む。
RM_TEST(Physics_Shapes_FitToMeshShapes) {
    using P = space3d::Shape;
    CHECK(ColliderShapeFor(P::Cone) == Shape::Cone && ColliderShapeFor(P::Pyramid) == Shape::Pyramid && ColliderShapeFor(P::Plane) == Shape::Box);
    CHECK(ColliderShapeFor(P::Box) == Shape::Box && ColliderShapeFor(P::Sphere) == Shape::Sphere && ColliderShapeFor(P::Cylinder) == Shape::Cylinder &&
          ColliderShapeFor(P::Capsule) == Shape::Capsule);
    Collider c;
    FitCollider(c, Shape::Cone, P::Cone);
    CHECK(c.shape == Shape::Cone && Near(c.radius, 0.5f) && Near(c.height, 1) && Near(c.offset.y, 0));
    FitCollider(c, Shape::Capsule, P::Capsule);
    CHECK(Near(c.radius, 0.5f) && Near(c.height, 2));
    FitCollider(c, Shape::Cylinder, P::Cylinder);
    CHECK(Near(c.radius, 0.5f) && Near(c.height, 1));
    FitCollider(c, Shape::Box, P::Plane);  // 平面: 下に薄い板 (上の面が平面の高さ)
    CHECK(Near(c.size.x, 10) && Near(c.size.y, 0.02f) && Near(c.size.z, 10) && Near(c.offset.y, -0.01f));
    FitCollider(c, Shape::Sphere, P::Capsule);  // 違う形: 包む
    CHECK(Near(c.radius, 1) && Near(c.offset.y, 0));
    FitCollider(c, Shape::Pyramid, P::Pyramid);
    CHECK(Near(c.size.x, 1) && Near(c.size.y, 1) && Near(c.size.z, 1));
    c.trigger = true;
    c.radius = 3;
    FitCollider(c, Shape::Mesh, P::Cone);  // メッシュ: 大きさを持たない
    CHECK(c.shape == Shape::Mesh && c.trigger && Near(c.radius, 3));
    CHECK(PrimitiveNamed("Cone") == P::Cone && PrimitiveNamed("Pyramid") == P::Pyramid && PrimitiveNamed("Plane") == P::Plane);
    CHECK(!PrimitiveNamed("Model") && !PrimitiveNamed("Teapot"));
    // メッシュの部品 (ゲーム制作 × 3D) を型とフィールドの名前で読む。
    Scene s = NewMeshScene();
    const int id = s.Create("mesh");
    Add<game_x_3d::MeshRenderer>(s, id).shape = game_x_3d::MeshShape::Pyramid;
    MeshSource m = MeshOf(*s.Find(id));
    CHECK(m.present && m.primitive == P::Pyramid);
    Get<game_x_3d::MeshRenderer>(s, id).shape = game_x_3d::MeshShape::Model;
    Get<game_x_3d::MeshRenderer>(s, id).model.guid = "0123456789abcdef0123456789abcdef";
    m = MeshOf(*s.Find(id));
    CHECK(m.present && !m.primitive && m.model.guid == "0123456789abcdef0123456789abcdef");
    CHECK(!MeshOf(*s.Find(Box3(s, "plain", {0, 0, 0}, {1, 1, 1}, std::nullopt))).present);
}

// 円錐・四角錐が落ちて底で立つ。動くメッシュのコライダー (凸包) も落ちて止まる (前は動かない物として扱った)。
// 動かない円錐の斜面にレイが当たる。動かないメッシュ (三角形のまま) の上に物が乗る。
RM_TEST(Physics_World_ConePyramidAndMovingMesh) {
    Scene s = NewMeshScene();
    Box3(s, "floor", {0, -0.5f, 0}, {60, 1, 60}, std::nullopt);
    auto shaped = [&](const char* name, Vec3 at, Shape shape, game_x_3d::MeshShape mesh, std::optional<Motion> motion) {
        const int id = s.Create(name);
        Add<space3d::Transform>(s, id).position = at;
        Add<game_x_3d::MeshRenderer>(s, id).shape = mesh;
        FitCollider(Add<Collider>(s, id), shape, *game_x_3d::ShapeOf(mesh));
        if (motion) Add<Rigidbody>(s, id).motion = *motion;
        return id;
    };
    using game_x_3d::MeshShape;
    const int cone = shaped("cone", {-4, 3, 0}, Shape::Cone, MeshShape::Cone, Motion::Dynamic);
    const int pyramid = shaped("pyramid", {0, 3, 0}, Shape::Pyramid, MeshShape::Pyramid, Motion::Dynamic);
    const int ball = shaped("ball", {4, 3, 0}, Shape::Mesh, MeshShape::Sphere, Motion::Dynamic);
    const int spike = shaped("spike", {10, 1, 0}, Shape::Cone, MeshShape::Cone, std::nullopt);
    const int stand = shaped("stand", {20, 0.5f, 0}, Shape::Mesh, MeshShape::Box, std::nullopt);
    const int onTop = Box3(s, "onTop", {20, 3, 0}, {1, 1, 1}, Motion::Dynamic);
    PhysicsWorld w;
    Run(w, s, 300);
    CHECK(w.Bodies() == 7);
    CHECK(Near(Get<space3d::Transform>(s, cone).position.y, 0.5f, 0.03f) && Near(Get<space3d::Transform>(s, cone).position.x, -4, 0.05f));
    CHECK(Near(Get<space3d::Transform>(s, pyramid).position.y, 0.5f, 0.03f) && Near(Get<space3d::Transform>(s, pyramid).position.x, 0, 0.05f));
    CHECK(Near(Get<space3d::Transform>(s, ball).position.y, 0.5f, 0.05f));
    CHECK(Near(Get<space3d::Transform>(s, onTop).position.y, 1.5f, 0.03f));  // 箱の形のメッシュの上面 (y = 1) に乗る
    // 円錐の軸から 0.2 の所の斜面: 先 (y = 1.5) から 0.2 x 2 下 (y = 1.1)。
    const auto hit = w.Raycast({10.2f, 5, 0}, {0, -1, 0}, 10);
    CHECK(hit && hit->entity == spike && Near(hit->point.y, 1.1f, 0.03f));
    (void)stand;
}

RM_TEST(Physics_Components_SaveAndLoad) {
    Scene s = NewScene();
    const int id = Box3(s, "box", {1, 2, 3}, {2, 3, 4}, Motion::Kinematic);
    auto& rb = Get<Rigidbody>(s, id);
    rb.mass = 7;
    rb.friction = 0.25f;
    rb.lockRotationY = true;
    auto& c = Get<Collider>(s, id);
    c.shape = Shape::Capsule;
    c.trigger = true;
    c.offset = {0, 1, 0};
    const json::Value saved = s.Save();
    Scene back = NewScene();
    back.Load(saved);
    const auto& rb2 = Get<Rigidbody>(back, id);
    const auto& c2 = Get<Collider>(back, id);
    CHECK(rb2.motion == Motion::Kinematic && Near(rb2.mass, 7) && Near(rb2.friction, 0.25f) && rb2.lockRotationY && !rb2.lockRotationX);
    CHECK(c2.shape == Shape::Capsule && c2.trigger && Near(c2.offset.y, 1) && Near(c2.size.z, 4));
}

RM_TEST(Physics_Speed_1000Boxes) {
    // 1000 個の箱が床に山になって落ちる: 1 ステップにかかる時間 (表示するだけ - 合否ではない)。
    Scene s = NewScene();
    Box3(s, "floor", {0, -0.5f, 0}, {100, 1, 100}, std::nullopt);
    for (int i = 0; i < 1000; ++i) {
        const float x = static_cast<float>(i % 10) * 1.5f - 7, z = static_cast<float>((i / 10) % 10) * 1.5f - 7;
        Box3(s, "box", {x, 1 + static_cast<float>(i / 100) * 1.5f, z}, {1, 1, 1}, Motion::Dynamic);
    }
    PhysicsWorld w;
    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();
    w.Step(s, kStep, kGravity, nullptr, nullptr);  // 最初: すべての物体を作る
    const auto t1 = Clock::now();
    constexpr int kSteps = 120;
    double worst = 0;
    for (int i = 0; i < kSteps; ++i) {
        const auto a = Clock::now();
        w.Step(s, kStep, kGravity, nullptr, nullptr);
        worst = std::max(worst, std::chrono::duration<double, std::milli>(Clock::now() - a).count());
    }
    const double total = std::chrono::duration<double, std::milli>(Clock::now() - t1).count();
    std::printf("  physics: 1000 boxes - first step (bodies made) %.2f ms, then %.3f ms a step on average (worst %.3f ms) over %d steps\n",
                std::chrono::duration<double, std::milli>(t1 - t0).count(), total / kSteps, worst, kSteps);
    CHECK(w.Bodies() == 1001);
}

// --- 速い物が薄い壁を抜けない (docs/NEXT_DESIGN.md 12 章。2026-12-10) ------------------------------------------------

RM_TEST(Physics_Fast_Formulas) {
    // 先の動き = 回る速さ × 届く長さ × 刻み。厚さより大きいと抜けそう。
    CHECK(Near(SpinLead(10, 2, 0.1f), 2));
    CHECK(SpinLead(-1, 2, 0.1f) == 0 && SpinLead(10, 0, 0.1f) == 0 && SpinLead(10, 2, 0) == 0);
    CHECK(SpinSubsteps(0.05f, 0.1f) == 0);   // 厚さより短い: 抜けない
    CHECK(SpinSubsteps(0.25f, 0.1f) == 3);   // 0.1 ずつに分ける
    CHECK(SpinSubsteps(0.11f, 0.1f) == 2);   // 少なくても 2
    CHECK(SpinSubsteps(100, 0.1f) == kMaxSpinSubsteps);
    CHECK(SpinSubsteps(0.002f, 0) == 2);     // 厚さ 0 は kMinThickness として数える
    // 全体の細かさ: 抜けそうな物が多いフレームだけ、上限まで。
    CHECK(CollisionSteps(3, 10, 4) == 1);              // 少ない
    CHECK(CollisionSteps(9, 3.2f, 4) == 4);            // 多い: 3.2 → 4
    CHECK(CollisionSteps(9, 1.5f, 4) == 2);            // 少なくても 2
    CHECK(CollisionSteps(20, 50, 3) == 3);             // 上限
    CHECK(CollisionSteps(20, 50, 1) == 1);             // 上限 1: 上げない
    CHECK(CollisionSteps(20, 50, 99) == kMaxCollisionSteps);
    CHECK(Near(ConeTipRadius(0.5f), 0.005f) && ConeTipRadius(-1) == 0);
}

namespace {

// 重力の無い、速さ `v` の小さな球 (半径 `r`)。
int Bullet(Scene& s, Vec3 at, float r = 0.05f) {
    const int id = s.Create("bullet");
    Add<space3d::Transform>(s, id).position = at;
    auto& c = Add<Collider>(s, id);
    c.shape = Shape::Sphere;
    c.radius = r;
    Add<Rigidbody>(s, id).gravityScale = 0;
    return id;
}

std::vector<HookCall> RunCollect(PhysicsWorld& w, Scene& s, int steps) {
    std::vector<HookCall> all, hooks;
    for (int i = 0; i < steps; ++i) {
        hooks.clear();
        w.Step(s, kStep, kGravity, &hooks, nullptr);
        all.insert(all.end(), hooks.begin(), hooks.end());
    }
    return all;
}

}  // namespace

// 秒速 500 m の球が、厚さ 1 cm の箱の壁で止まる (段 1: Jolt のすり抜け防止)。
RM_TEST(Physics_Fast_BulletStopsAtThinWall) {
    Scene s = NewScene();
    Box3(s, "wall", {0, 0, 0}, {0.01f, 4, 4}, std::nullopt);
    const int bullet = Bullet(s, {-5, 0, 0});
    PhysicsWorld w;
    CHECK(w.SetVelocity(s, bullet, {500, 0, 0}));
    Run(w, s, 10);
    CHECK(Get<space3d::Transform>(s, bullet).position.x < 0);
}

// 秒速 500 m の球が厚さ 1 cm のトリガーを 1 刻みで通り過ぎても、入った・出たが 1 回ずつ (入ったが先)。穴 1。
RM_TEST(Physics_Fast_TriggerPassedInOneStep) {
    Scene s = NewScene();
    const int zone = Box3(s, "zone", {0, 0, 0}, {0.01f, 4, 4}, std::nullopt);
    Get<Collider>(s, zone).trigger = true;
    const int bullet = Bullet(s, {-5, 0, 0});
    PhysicsWorld w;
    CHECK(w.SetVelocity(s, bullet, {500, 0, 0}));
    const std::vector<HookCall> all = RunCollect(w, s, 5);
    CHECK(Get<space3d::Transform>(s, bullet).position.x > 3);  // 止まらない
    CHECK(Count(all, bullet, RM_HOOK_TRIGGER_ENTER) == 1 && Count(all, bullet, RM_HOOK_TRIGGER_EXIT) == 1);
    CHECK(Count(all, zone, RM_HOOK_TRIGGER_ENTER) == 1 && Count(all, zone, RM_HOOK_TRIGGER_EXIT) == 1);
    const auto enter = std::find_if(all.begin(), all.end(), [&](const HookCall& h) { return h.entity == bullet && h.hook == RM_HOOK_TRIGGER_ENTER; });
    const auto exit = std::find_if(all.begin(), all.end(), [&](const HookCall& h) { return h.entity == bullet && h.hook == RM_HOOK_TRIGGER_EXIT; });
    CHECK(enter < exit && enter->other == zone);
    // ゆっくり通るときは今までどおり (重ねて出さない)。
    Scene slow = NewScene();
    const int zone2 = Box3(slow, "zone", {0, 0, 0}, {1, 4, 4}, std::nullopt);
    Get<Collider>(slow, zone2).trigger = true;
    const int ball = Bullet(slow, {-3, 0, 0});
    PhysicsWorld w2;
    CHECK(w2.SetVelocity(slow, ball, {5, 0, 0}));
    const std::vector<HookCall> calm = RunCollect(w2, slow, 120);
    CHECK(Count(calm, ball, RM_HOOK_TRIGGER_ENTER) == 1 && Count(calm, ball, RM_HOOK_TRIGGER_EXIT) == 1);
}

// 片面のメッシュ (平面のモデル) は、両面で当たるなら上からも下からも止める。切ると片側からは抜ける。穴 2。
RM_TEST(Physics_Fast_DoubleSidedMesh) {
    auto shoot = [](bool doubleSided, float from) {
        Scene s = NewMeshScene();
        const int plane = s.Create("plane");
        Add<space3d::Transform>(s, plane);
        Add<game_x_3d::MeshRenderer>(s, plane).shape = game_x_3d::MeshShape::Plane;
        auto& c = Add<Collider>(s, plane);
        c.shape = Shape::Mesh;
        c.doubleSided = doubleSided;
        const int ball = Bullet(s, {0.3f, from, 0.2f}, 0.1f);
        PhysicsWorld w;
        w.SetVelocity(s, ball, {0, from > 0 ? -50.f : 50.f, 0});
        Run(w, s, 20);
        const float y = Get<space3d::Transform>(s, ball).position.y;
        return from > 0 ? y > 0 : y < 0;  // 止まった (向こうへ抜けていない)
    };
    CHECK(Collider{}.doubleSided);  // 既定はオン
    CHECK(shoot(true, 2) && shoot(true, -2));
    CHECK(shoot(false, 2) != shoot(false, -2));  // 切ると片側 (裏) からは抜ける
}

// 速い円錐が薄い壁で止まる (先を丸めて、すり抜け防止が効く)。穴 3。
RM_TEST(Physics_Fast_ConeStopsAtThinWall) {
    Scene s = NewScene();
    Box3(s, "wall", {0, 0, 0}, {0.01f, 4, 4}, std::nullopt);
    const int cone = s.Create("cone");
    Add<space3d::Transform>(s, cone).position = {-5, 0, 0};
    auto& c = Add<Collider>(s, cone);
    c.shape = Shape::Cone;
    c.radius = 0.2f;
    c.height = 0.4f;
    Add<Rigidbody>(s, cone).gravityScale = 0;
    PhysicsWorld w;
    CHECK(w.SetVelocity(s, cone, {300, 0, 0}));
    Run(w, s, 10);
    CHECK(Get<space3d::Transform>(s, cone).position.x < 0);
}

// MoveTo: 壁の手前で止まり、止めた物を返す。床の上を横に動くのは止めない。空いていれば着く。形の無い物はそのまま置く。穴 4。
RM_TEST(Physics_Fast_MoveToStopsBeforeWall) {
    Scene s = NewScene();
    Box3(s, "floor", {0, -0.5f, 0}, {40, 1, 40}, std::nullopt);
    const int wall = Box3(s, "wall", {3, 1, 0}, {1, 2, 4}, std::nullopt);  // x = 2.5 〜 3.5
    const int box = Box3(s, "box", {0, 0.5f, 0}, {1, 1, 1}, Motion::Dynamic);
    PhysicsWorld w;
    Run(w, s, 60);  // 床の上で止まる
    PhysicsWorld::MoveResult r = w.MoveTo(s, box, {10, 0.5f, 0});
    CHECK(r.moved && r.hit && r.hit->entity == wall);
    const Vec3 at = Get<space3d::Transform>(s, box).position;
    CHECK(Near(at.x, 2, 0.02f) && at.x < 2.0001f && Near(at.y, 0.5f, 0.03f));  // 箱の半分 (0.5) だけ壁の手前
    CHECK(r.hit && Near(r.hit->distance, 2, 0.02f) && r.hit->normal.x < -0.9f);
    // 同じフレームのレイも新しい所を見る (物体もすぐ動いた)。
    const auto ray = w.Raycast({at.x, 5, 0}, {0, -1, 0}, 10);
    CHECK(ray && ray->entity == box);
    // 戻る: 何にも当たらない。
    r = w.MoveTo(s, box, {-4, 0.5f, 1});
    CHECK(r.moved && !r.hit && Near(Get<space3d::Transform>(s, box).position.x, -4) && Near(Get<space3d::Transform>(s, box).position.z, 1));
    // コライダーの無い物はそのまま置く。無い物は何もしない。
    const int empty = s.Create("empty");
    Add<space3d::Transform>(s, empty);
    r = w.MoveTo(s, empty, {9, 9, 9});
    CHECK(r.moved && !r.hit && Near(Get<space3d::Transform>(s, empty).position.x, 9));
    CHECK(!w.MoveTo(s, 9999, {0, 0, 0}).moved);
    // キャラクターも壁の手前で止まる。
    const int hero = s.Create("hero");
    Add<space3d::Transform>(s, hero).position = {0, 0.01f, -1};
    Add<Character>(s, hero);
    Run(w, s, 30);
    r = w.MoveTo(s, hero, {10, Get<space3d::Transform>(s, hero).position.y, -1});
    CHECK(r.hit && r.hit->entity == wall && Get<space3d::Transform>(s, hero).position.x < 2.5f - 0.29f);
}

namespace {

// Y のまわりに回る細い棒 (長さ 2、太さ 5 cm。重力なし)。始めは +Z を向く。
int Rod(Scene& s) {
    const int id = Box3(s, "rod", {0, 0, 0}, {0.05f, 0.05f, 2}, Motion::Dynamic);
    Get<Rigidbody>(s, id).gravityScale = 0;
    return id;
}

// 棒の先 (+Z の端) の向き (度。+Z から +X へ)。
float RodAngle(Scene& s, int rod) {
    const Pose p = PoseOf(space3d::WorldMatrix(space3d::Mat4{}, Get<space3d::Transform>(s, rod)));
    return std::atan2(p.turn.m[2][0], p.turn.m[2][2]) * 180.f / 3.14159265f;
}

// 棒の先の側の半分 (中心から +Z の端まで) が x = `x` を通る所の z。届かないときは大きな数。
float RodZAt(Scene& s, int rod, float x) {
    const Pose p = PoseOf(space3d::WorldMatrix(space3d::Mat4{}, Get<space3d::Transform>(s, rod)));
    const float dx = p.turn.m[2][0], dz = p.turn.m[2][2];
    if (dx < 1e-3f) return 1e9f;
    const float t = (x - p.position.x) / dx;
    return t >= 0 && t <= 1 ? p.position.z + t * dz : 1e9f;
}

}  // namespace

// 速く回る棒が、薄い壁を抜けない (段 2: 回る速さを落とす)。壁が無ければ、その速さで向こうまで回る。穴 5。
// 壁に当たった棒は押されて横にずれ、そのまま回り続けてよい (向きは 90 度を越える)。抜けたかは、壁の真ん中 (x = 0.8) で
// 棒が壁の向こう (z が負) に出たかで見る。
RM_TEST(Physics_Fast_SpinningRodDoesNotPassThinWall) {
    // 1 刻みに 40 度: 80 度の次は 120 度。90 度の所 (棒が +X を向く) にある厚さ 1 cm の壁を、ふつうなら飛び越える。
    constexpr float kSpin = 2400;
    {
        Scene s = NewScene();
        const int rod = Rod(s);
        PhysicsWorld w;
        CHECK(w.SetAngularVelocity(s, rod, {0, kSpin, 0}));
        Run(w, s, 3);
        CHECK(RodAngle(s, rod) > 100);  // 壁が無い: 回り続ける
        const auto spin = w.AngularVelocity(s, rod);
        CHECK(spin && spin->y > kSpin * 0.99f && spin->y <= kSpin);  // (Jolt の回転の減衰で少し落ちる)
    }
    Scene s = NewScene();
    const int rod = Rod(s);
    Box3(s, "wall", {0.9f, 0, 0}, {0.6f, 0.5f, 0.01f}, std::nullopt);  // x = 0.6 〜 1.2、z = ±0.005
    PhysicsWorld w;
    CHECK(w.SetAngularVelocity(s, rod, {0, kSpin, 0}));
    float least = 1e9f;
    for (int i = 0; i < 30; ++i) {
        Run(w, s, 1);
        least = std::min(least, RodZAt(s, rod, 0.8f));
        if (i == 0) CHECK(w.SpinsAtRisk() == 1);
    }
    CHECK(least > -0.005f);  // 壁 (z = ±0.005) の向こうへ出ていない
    CHECK(std::fabs(w.AngularVelocity(s, rod)->y) < 2000);  // 壁で回る速さが落ちた
}

// 段 3: 抜けそうな物が多いフレームだけ、全体の細かさを物理の設定の上限まで上げる。上限 1 なら上げない。
RM_TEST(Physics_Fast_ManySpinnersRaiseCollisionSteps) {
    for (const int most : {4, 1}) {
        Scene s = NewScene();
        s.SetSettingTypes({&reflect::TypeOf<PhysicsSettings>()});
        CHECK(s.Setting<PhysicsSettings>()->maxCollisionSteps == 1);  // 既定: 上げない (今までと同じ)
        s.Setting<PhysicsSettings>()->maxCollisionSteps = most;
        std::vector<int> rods;
        for (int i = 0; i < kSpinCrowd + 2; ++i) {
            const int r = Rod(s);
            Get<space3d::Transform>(s, r).position = {static_cast<float>(i) * 5, 0, 0};
            rods.push_back(r);
        }
        PhysicsWorld w;
        for (const int r : rods) w.SetAngularVelocity(s, r, {0, 2400, 0});
        w.Step(s, kStep, kGravity, nullptr, nullptr);
        CHECK(w.SpinsAtRisk() == kSpinCrowd + 2);
        CHECK(w.CollisionStepsUsed() == most);
        // 止まると戻る。
        for (const int r : rods) w.SetAngularVelocity(s, r, {0, 0, 0});
        w.Step(s, kStep, kGravity, nullptr, nullptr);
        CHECK(w.SpinsAtRisk() == 0 && w.CollisionStepsUsed() == 1);
    }
}

// 剛体の「回る速さの上限」(度/秒) が効く。保存と読み込み (新しい欄の既定)。
RM_TEST(Physics_Fast_MaxSpinAndNewFields) {
    Scene s = NewScene();
    const int rod = Rod(s);
    Get<Rigidbody>(s, rod).maxAngularSpeed = 90;
    PhysicsWorld w;
    w.SetAngularVelocity(s, rod, {0, 1000, 0});
    Run(w, s, 2);
    const auto spin = w.AngularVelocity(s, rod);
    CHECK(spin && spin->y <= 90.5f && spin->y > 80);
    // 前のプロジェクト (欄が無い) は既定で読む: 2700 度/秒・両面・細かさ 1。
    const Rigidbody rb;
    const Collider c;
    const PhysicsSettings ps;
    CHECK(Near(rb.maxAngularSpeed, 2700) && c.doubleSided && ps.maxCollisionSteps == 1);
}

// --- スクリプト API の残り (版 5) -----------------------------------------------------------------------------------

RM_TEST(Physics_Api_TorqueSpinSleepAndOverlap) {
    Scene s = NewScene();
    const int floor = Box3(s, "floor", {0, -0.5f, 0}, {40, 1, 40}, std::nullopt);
    const int a = Box3(s, "a", {0, 0.5f, 0}, {1, 1, 1}, Motion::Dynamic);
    const int b = Box3(s, "b", {3, 0.5f, 0}, {1, 1, 1}, Motion::Dynamic);
    const int zone = Box3(s, "zone", {0, 0.5f, 3}, {1, 1, 1}, std::nullopt);
    Get<Collider>(s, zone).trigger = true;
    const int floating = Box3(s, "floating", {0, 10, 0}, {1, 1, 1}, Motion::Dynamic);
    Get<Rigidbody>(s, floating).gravityScale = 0;
    PhysicsWorld w;
    Run(w, s, 120);  // 2 秒: 止まって眠る
    CHECK(w.Sleeping(a) == true && w.Sleeping(b) == true);
    CHECK(!w.Sleeping(9999) && !w.Sleeping(floor));  // 無い物・動かない物 (床) は答えない
    CHECK(w.WakeUp(s, a) && w.Sleeping(a) == false);
    // トルク: 浮いた箱が Y のまわりに回り出す (度/秒)。角の力積はすぐ。
    CHECK(w.AddTorque(s, floating, {0, 10, 0}, false));
    Run(w, s, 1);
    const auto spin = w.AngularVelocity(s, floating);
    CHECK(spin && spin->y > 1 && Near(spin->x, 0) && Near(spin->z, 0));
    CHECK(w.AddTorque(s, floating, {0, 0, 0}, true));
    CHECK(w.SetAngularVelocity(s, floating, {0, 0, 90}) && Near(w.AngularVelocity(s, floating)->z, 90, 0.01f));
    // 重心からずれた所を押す: 進み、回りもする。
    w.SetAngularVelocity(s, floating, {0, 0, 0});
    CHECK(w.AddForceAtPoint(s, floating, {0, 0, 1}, {0.5f, 10, 0}, true));
    CHECK(w.Velocity(s, floating)->z > 0.5f && std::fabs(w.AngularVelocity(s, floating)->y) > 1);
    CHECK(!w.AddTorque(s, floor, {0, 1, 0}, false));  // 動かない物には効かない
    // 球に重なる物 (番号の順。トリガーは選んだときだけ。除く物)。
    std::vector<int> near = w.OverlapSphere({0, 0.5f, 0}, 1.5f);
    CHECK(std::find(near.begin(), near.end(), a) != near.end() && std::find(near.begin(), near.end(), b) == near.end());
    CHECK(std::find(near.begin(), near.end(), zone) == near.end() && std::is_sorted(near.begin(), near.end()));
    near = w.OverlapSphere({0, 0.5f, 1.5f}, 1.2f, a, true);
    CHECK(std::find(near.begin(), near.end(), zone) != near.end() && std::find(near.begin(), near.end(), a) == near.end());
    CHECK(w.OverlapSphere({0, 50, 0}, 1).empty() && w.OverlapSphere({0, 0, 0}, 0).empty());
}

// 触れ終わり (OnCollisionExit): 離れたときに 1 回、両方の物に。
RM_TEST(Physics_Api_CollisionExitOnceWhenApart) {
    Scene s = NewScene();
    const int wall = Box3(s, "wall", {0, 0, 0}, {1, 4, 4}, std::nullopt);
    const int ball = Bullet(s, {-3, 0, 0}, 0.2f);
    PhysicsWorld w;
    w.SetVelocity(s, ball, {5, 0, 0});
    // 当たって止まり、眠る (Jolt は眠ると「離れた」と知らせるが、触れ終わりにはしない)。
    std::vector<HookCall> all = RunCollect(w, s, 120);
    CHECK(w.Sleeping(ball) == true);
    CHECK(Count(all, ball, RM_HOOK_HIT) == 1 && Count(all, ball, RM_HOOK_COLLISION_EXIT) == 0);
    // 起こすだけ (触れたまま): 触れ始めも触れ終わりも出ない。
    CHECK(w.WakeUp(s, ball));
    all = RunCollect(w, s, 5);
    CHECK(Count(all, ball, RM_HOOK_HIT) == 0 && Count(all, ball, RM_HOOK_COLLISION_EXIT) == 0);
    w.SetVelocity(s, ball, {-5, 0, 0});  // 離れる
    all = RunCollect(w, s, 30);
    CHECK(Count(all, ball, RM_HOOK_COLLISION_EXIT) == 1 && Count(all, wall, RM_HOOK_COLLISION_EXIT) == 1);
    const auto exit = std::find_if(all.begin(), all.end(), [&](const HookCall& h) { return h.entity == ball && h.hook == RM_HOOK_COLLISION_EXIT; });
    CHECK(exit != all.end() && exit->other == wall);
}

// 重力を読む・書く (スクリプトの部分 版 5: シーンの「重力」)。
RM_TEST(Physics_Api_GravityThroughScriptPart) {
    Scene s = NewScene();
    s.SetSettingTypes({&reflect::TypeOf<PhysicsSettings>()});
    game_production::ScriptWorld world;
    world.scene = &s;
    const auto& part = ScriptPhysicsPart5();
    CHECK(std::string(part.name) == RM_PART_PHYSICS && part.version == RM_PART_PHYSICS_VERSION5);
    const auto* api = static_cast<const RmPhysicsApi5*>(part.table);
    float g[3] = {0, 0, 0};
    CHECK(api->getGravity(&world, g) == 1 && Near(g[1], -9.81f));
    const float moon[3] = {0, -1.6f, 0};
    CHECK(api->setGravity(&world, moon) == 1 && Near(s.Setting<PhysicsSettings>()->gravity.y, -1.6f));
    CHECK(api->getGravity(&world, g) == 1 && Near(g[1], -1.6f));
    // 物の無い番号: 0 を返し、何もしない。
    float v[3] = {1, 1, 1};
    CHECK(api->getAngularVelocity(&world, 9999, v) == 0 && v[0] == 0 && api->isSleeping(&world, 9999) == 0);
    uint64_t found[4];
    CHECK(api->overlapSphere(&world, g, 1, 0, 0, found, 4) == 0);
}

// 固定の刻みの前に呼ぶ (OnFixedUpdate の土台): 刻みごとに 1 回、その刻みのシステムより前に。
RM_TEST(Physics_Hooks_BeforeFixedRunsBeforeEachStep) {
    static std::string order;
    order.clear();
    static const game_production::SystemInfo kFixed{"記録", game_production::SystemPhase::Fixed, 0,
                                                    [](game_production::SystemContext&) { order += "S"; }};
    const game_production::SystemInfo* list[] = {&kFixed};
    game_production::SystemRunner r;
    r.SetSystems(list);
    Scene s = NewScene();
    float seen = 0;
    CHECK(r.Advance(s, 0.1, 0.02f, [&](float step) {
        order += "F";
        seen = step;
    }) == 5);
    CHECK(order == "FSFSFSFSFS" && Near(seen, 0.02f));
    order.clear();
    CHECK(r.Advance(s, 0.01, 0.02f, [&](float) { order += "F"; }) == 0);  // 刻みが来ない: 呼ばない
    CHECK(order.empty());
}

namespace {

// 手作りのスクリプト: 固定の刻みと触れ終わりを数える (ABI 8 のフック)。
struct FixedProbe {
    int fixed = 0, exits = 0;
    float lastDt = 0, worldDt = 0;
};
game_production::ScriptWorld* g_probeWorld = nullptr;
void ProbeFixed(void* p, RmEntityId, float dt) {
    auto& f = *static_cast<FixedProbe*>(p);
    ++f.fixed;
    f.lastDt = dt;
    f.worldDt = g_probeWorld ? g_probeWorld->dt : -1;  // (rm::DeltaTime() が返すもの)
}
void ProbeExit(void* p, RmEntityId, RmEntityId other) { static_cast<FixedProbe*>(p)->exits += static_cast<int>(other); }
void ProbeConstruct(void* p) { new (p) FixedProbe(); }
void ProbeDestruct(void* p) { static_cast<FixedProbe*>(p)->~FixedProbe(); }
void ProbeCopy(void* d, const void* s) { *static_cast<FixedProbe*>(d) = *static_cast<const FixedProbe*>(s); }
uint64_t NoStringGet(const void*, char* buf, uint64_t cap) {
    if (buf && cap) buf[0] = 0;
    return 0;
}
void NoStringSet(void*, const char*, uint64_t) {}
const RmScriptDesc kProbe[] = {{.name = "test::FixedProbe",
                                .label = "固定の刻みを数える",
                                .header = "FixedProbe.h",
                                .size = sizeof(FixedProbe),
                                .align = alignof(FixedProbe),
                                .fields = nullptr,
                                .fieldCount = 0,
                                .construct = &ProbeConstruct,
                                .destruct = &ProbeDestruct,
                                .copy = &ProbeCopy,
                                .onCollisionExit = &ProbeExit,
                                .onFixedUpdate = &ProbeFixed}};
const RmModule kProbeModule{RM_ABI_VERSION, game_production::kEngineDebug ? static_cast<uint32_t>(RmModuleFlag_Debug) : 0u, 1, kProbe, &NoStringGet,
                            &NoStringSet};

}  // namespace

// OnFixedUpdate: 始まったスクリプトに、刻みの秒数で (その間 rm::DeltaTime も刻みの秒数。終わると元に戻る)。OnCollisionExit も届く。
RM_TEST(Physics_Hooks_FixedUpdateAndCollisionExitReachScripts) {
    static_assert(RM_ABI_VERSION >= 8u && RM_HOOK_COLLISION_EXIT == 9 && RM_HOOK_FIXED_UPDATE == 10);
    game_production::ScriptModule m;
    m.Adopt(kProbeModule);
    Scene s;
    s.SetComponentTypes(m.Types(), m.Types());
    const int e = s.Create("E");
    s.AddComponent(e, m.Find("test::FixedProbe")->desc);
    game_production::ScriptWorld w;
    g_probeWorld = &w;
    game_production::ScriptRunner r;
    r.FixedStep(s, w, m, {}, 0.02f);  // まだ始まっていない (BeginPlay の前): 呼ばない
    r.Frame(s, w, m, {}, 0.1f);       // 始める
    r.FixedStep(s, w, m, {}, 0.02f);
    r.FixedStep(s, w, m, {}, 0.02f);
    const auto& probe = *static_cast<const FixedProbe*>(s.Find(e)->FindComponent("test::FixedProbe")->value.Get());
    CHECK(probe.fixed == 2 && Near(probe.lastDt, 0.02f) && Near(probe.worldDt, 0.02f) && Near(w.dt, 0.1f));
    const HookCall exit[] = {{e, RM_HOOK_COLLISION_EXIT, 7}};
    r.Deliver(s, w, m, {}, exit);
    CHECK(probe.exits == 7);
    r.Stop(s, w, m, {});
    g_probeWorld = nullptr;
}

