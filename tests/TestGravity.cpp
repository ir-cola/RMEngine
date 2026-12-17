// 重力の場 (docs/GRAVITY.md) のテスト: 場所ごとの重力の計算 (Gravity.h - 純粋) と、物理の世界 (PhysicsWorld - Jolt)
// で物が星に落ちる・場を切る・スクリプトの部分 (版 7・版 8)・2D の場 (2D の玉が落ちる・2D のキャラクターが丸い星を一周)。キャラクターが星を一周歩くのは TestGravityWalk.cpp。

#include "Test.h"

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Gravity.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/physics/runtime/ScriptPhysics.h"
#include "rm_engine/physics/runtime/sdk/RMPhysicsAbi.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <cmath>
#include <optional>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::physics;
using game_production::Scene;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }
bool Near(Vec3 a, Vec3 b, float eps = 1e-3f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps); }
float Len(Vec3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

constexpr float kStep = 1.f / 60.f;
const Vec3 kGravity{0, -9.81f, 0};

// 位置 `at` に、回転なし・大きさ 1 で置いた場。
GravitySource Placed(const GravityField& f, Vec3 at, int entity = 1) {
    space3d::Transform t;
    t.position = at;
    return SourceOf(entity, f, space3d::LocalMatrix(t));
}

GravityField Field(GravityShape shape, GravityReach reach = GravityReach::Sphere, float radius = 10) {
    GravityField f;
    f.shape = shape;
    f.reach = reach;
    f.radius = radius;
    return f;
}

Scene NewScene() {
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<Rigidbody>(),
                         &reflect::TypeOf<Collider>(), &reflect::TypeOf<Collider2D>(), &reflect::TypeOf<Character>(),
                         &reflect::TypeOf<GravityField>()});
    s.SetSettingTypes({&reflect::TypeOf<PhysicsSettings>()});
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

// 半径 `radius` の動かない球の星 (中心 `at`) と、その重力の場 (形 `shape`・範囲の半径 `reach`)。
int Planet(Scene& s, Vec3 at, float radius, GravityShape shape, float reach) {
    const int id = s.Create("星");
    Add<space3d::Transform>(s, id).position = at;
    Collider& c = Add<Collider>(s, id);
    c.shape = Shape::Sphere;
    c.radius = radius;
    GravityField& f = Add<GravityField>(s, id);
    f.shape = shape;
    f.radius = reach;
    return id;
}

int Ball(Scene& s, Vec3 at, float radius = 0.25f) {
    const int id = s.Create("玉");
    Add<space3d::Transform>(s, id).position = at;
    Collider& c = Add<Collider>(s, id);
    c.shape = Shape::Sphere;
    c.radius = radius;
    Add<Rigidbody>(s, id);
    return id;
}

Vec3 At(Scene& s, int id) { return Get<space3d::Transform>(s, id).position; }

void Run(PhysicsWorld& w, Scene& s, int steps) {
    for (int i = 0; i < steps; ++i) w.Step(s, kStep, kGravity, nullptr, nullptr);
}

}  // namespace

// --- 純粋な計算 --------------------------------------------------------------------------------------------------

// 点: 範囲の中は中心へ、外はシーンの重力。向き: 物と一緒に回る。
RM_TEST(Gravity_PointAndDirection) {
    const GravitySource point = Placed(Field(GravityShape::Point), {0, 5, 0});
    const GravitySample in = GravityAt(std::span(&point, 1), {3, 5, 0}, kGravity);
    CHECK(Near(in.gravity, {-9.81f, 0, 0}) && in.from == GravityFrom::Point && in.entity == 1);
    const GravitySample out = GravityAt(std::span(&point, 1), {20, 5, 0}, kGravity);
    CHECK(Near(out.gravity, kGravity) && out.from == GravityFrom::Scene && out.entity == 0);
    // 中心ちょうど: 向きが決まらない (0)。
    CHECK(Near(GravityAt(std::span(&point, 1), {0, 5, 0}, kGravity).gravity, {0, 0, 0}));

    // 向き (箱の範囲): Z まわりに 90 度回した物の (0, -1, 0) はワールドの (1, 0, 0)。強さ 5。
    GravityField dir = Field(GravityShape::Direction, GravityReach::Box);
    dir.size = {4, 4, 4};
    dir.strength = 5;
    space3d::Transform t;
    t.rotation = {0, 0, 90};
    const GravitySource turned = SourceOf(2, dir, space3d::LocalMatrix(t));
    const GravitySample g = GravityAt(std::span(&turned, 1), {1, 1.5f, 0}, kGravity);
    CHECK(Near(g.gravity, {5, 0, 0}) && g.from == GravityFrom::Direction);
    CHECK(!Curved(GravityFrom::Direction) && !Curved(GravityFrom::Scene) && Curved(GravityFrom::Point) && Curved(GravityFrom::Surface));
    CHECK(Near(GravityAt(std::span(&turned, 1), {1, 2.5f, 0}, kGravity).gravity, kGravity));  // (箱の外)
}

// 線: 軸 (Y) へ。外へ: 軸の線から / 中心の点から 外へ。
RM_TEST(Gravity_LineAndOutward) {
    GravityField line = Field(GravityShape::Line, GravityReach::Capsule, 10);
    line.height = 40;
    const GravitySource s = Placed(line, {0, 0, 0});
    CHECK(Near(GravityAt(std::span(&s, 1), {3, 7, 4}, kGravity).gravity, {-9.81f * 0.6f, 0, -9.81f * 0.8f}));
    GravityField out = Field(GravityShape::Outward, GravityReach::Sphere, 10);
    const GravitySource fromLine = Placed(out, {0, 0, 0});
    const GravitySample a = GravityAt(std::span(&fromLine, 1), {0, 5, 3}, kGravity);
    CHECK(Near(a.gravity, {0, 0, 9.81f}) && a.from == GravityFrom::Outward);
    out.outwardFrom = GravityOutwardFrom::Point;
    const GravitySource fromPoint = Placed(out, {0, 0, 0});
    CHECK(Near(GravityAt(std::span(&fromPoint, 1), {0, 3, 4}, kGravity).gravity, {0, 9.81f * 0.6f, 9.81f * 0.8f}));
}

// 面: コライダーの一番近い面へ (面の外向きの法線の反対)。面が分からない・形の中: 中心へ。
RM_TEST(Gravity_SurfaceAndFallback) {
    GravitySource s = Placed(Field(GravityShape::Surface), {0, 0, 0});
    const GravitySample none = GravityAt(std::span(&s, 1), {0, 4, 0}, kGravity);  // (コライダーなし: 中心へ)
    CHECK(Near(none.gravity, {0, -9.81f, 0}) && none.from == GravityFrom::Surface);
    // 上の面が y = 1 の平らな箱の上: 法線 (0, 1, 0) の面へ。横にずれても真下。
    s.surface = [](Vec3 p) -> std::optional<SurfaceHit> {
        if (p.y < 1) return SurfaceHit{{p.x, 1, p.z}, {0, 1, 0}, -0.1f};  // (中)
        return SurfaceHit{{p.x, 1, p.z}, {0, 1, 0}, p.y - 1};
    };
    CHECK(Near(GravityAt(std::span(&s, 1), {3, 4, 2}, kGravity).gravity, {0, -9.81f, 0}));
    CHECK(Near(GravityAt(std::span(&s, 1), {3, 0, 0}, kGravity).gravity, {-9.81f, 0, 0}));  // (形の中: 中心へ)
}

// 距離の 2 乗で弱まる: 縁で強さ × 割合。その √割合 の距離より内側は強さのまま。
RM_TEST(Gravity_InverseSquareEdgeRatio) {
    GravityField f = Field(GravityShape::Point, GravityReach::Sphere, 10);
    f.falloff = GravityFalloff::InverseSquare;
    f.edgeRatio = 0.25f;
    const GravitySource s = Placed(f, {0, 0, 0});
    CHECK(Near(Len(FieldGravity(s, {10, 0, 0})), 9.81f * 0.25f));
    CHECK(Near(Len(FieldGravity(s, {4, 0, 0})), 9.81f));
    CHECK(Near(Len(FieldGravity(s, {0, 7.0710678f, 0})), 9.81f * 0.5f));
    // 大きさを 2 倍にした星: 範囲も 2 倍 (縁は 20 m)。縁の割合は同じ。
    space3d::Transform t;
    t.scale = {2, 2, 2};
    const GravitySource big = SourceOf(1, f, space3d::LocalMatrix(t));
    CHECK(InsideReach(big, {19, 0, 0}) && !InsideReach(big, {21, 0, 0}));
    CHECK(Near(Len(FieldGravity(big, {20, 0, 0})), 9.81f * 0.25f));
    // 範囲がどこまでも: 弱まらない。
    f.reach = GravityReach::Everywhere;
    CHECK(Near(Len(FieldGravity(Placed(f, {0, 0, 0}), {100, 0, 0})), 9.81f));
}

// 範囲の出口の距離 (弱まり方の縁): 球・箱・カプセル。
RM_TEST(Gravity_ExitDistance) {
    const GravitySource sphere = Placed(Field(GravityShape::Point, GravityReach::Sphere, 10), {0, 0, 0});
    CHECK(Near(ExitDistance(sphere, {3, 0, 0}, {1, 0, 0}), 7));
    CHECK(Near(ExitDistance(sphere, {3, 0, 0}, {-1, 0, 0}), 13));
    GravityField box = Field(GravityShape::Point, GravityReach::Box);
    box.size = {4, 6, 8};
    CHECK(Near(ExitDistance(Placed(box, {0, 0, 0}), {1, 0, 0}, {0, 1, 0}), 3));
    GravityField cap = Field(GravityShape::Line, GravityReach::Capsule, 2);
    cap.height = 10;  // (まっすぐな所は y -3..3、端は半径 2 の半球)
    const GravitySource c = Placed(cap, {0, 0, 0});
    CHECK(Near(ExitDistance(c, {0, 0, 0}, {1, 0, 0}), 2, 1e-3f));
    CHECK(Near(ExitDistance(c, {0, 0, 0}, {0, 1, 0}), 5, 1e-3f));
    CHECK(InsideReach(c, {0, 4.9f, 0}) && !InsideReach(c, {1.9f, 4.9f, 0}));
}

// 重なり (TestEngine と同じ): 範囲に入るとシーンの重力は消える。下にする = 1 つを選ぶ (優先度 → 範囲のある物 → 近い)、
// 引き寄せる = 全部足す。
RM_TEST(Gravity_OverlapRules) {
    std::vector<GravitySource> s;
    s.push_back(Placed(Field(GravityShape::Point), {-6, 0, 0}, 1));
    s.push_back(Placed(Field(GravityShape::Point), {6, 0, 0}, 2));
    // 2 つの星の間: 近い方へ (シーンの重力は無い)。
    GravitySample g = GravityAt(s, {-1, 0, 0}, kGravity);
    CHECK(Near(g.gravity, {-9.81f, 0, 0}) && g.entity == 1);
    g = GravityAt(s, {1, 0, 0}, kGravity);
    CHECK(Near(g.gravity, {9.81f, 0, 0}) && g.entity == 2);
    // 優先度が大きい方が勝つ (遠くても)。
    s[1].field.priority = 1;
    CHECK(GravityAt(s, {-1, 0, 0}, kGravity).entity == 2);
    s[1].field.priority = 0;
    // 範囲のある物が「どこまでも」より先 (どこまでもの方が近くても)。
    s[0].field.reach = GravityReach::Everywhere;
    CHECK(GravityAt(s, {-1, 0, 0}, kGravity).entity == 2);
    s[0].field.reach = GravityReach::Sphere;
    // 引き寄せる: 下にするの上に足す。引き寄せるだけなら全部足す。
    GravityField pull = Field(GravityShape::Direction, GravityReach::Everywhere);
    pull.work = GravityWork::Pull;
    pull.direction = {0, 0, 1};
    pull.strength = 2;
    s.push_back(Placed(pull, {0, 0, 0}, 3));
    g = GravityAt(s, {1, 0, 0}, kGravity);
    CHECK(Near(g.gravity, {9.81f, 0, 2}) && g.entity == 2 && g.from == GravityFrom::Point);
    s[0].field.enabled = s[1].field.enabled = false;  // (切ってある場は無いのと同じ)
    s.push_back(Placed(pull, {0, 0, 0}, 4));
    g = GravityAt(s, {1, 0, 0}, kGravity);
    CHECK(Near(g.gravity, {0, 0, 4}) && g.from == GravityFrom::Direction);
}

// G3: 同じ優先度の「下にする」の混ぜ方 (一番近い場の欄で決まる)。距離で混ぜると真ん中でなめらか、足すと打ち消し合う。
RM_TEST(Gravity_BlendModes) {
    std::vector<GravitySource> s;
    s.push_back(Placed(Field(GravityShape::Point, GravityReach::Sphere, 30), {-10, 0, 0}, 1));
    s.push_back(Placed(Field(GravityShape::Point, GravityReach::Sphere, 30), {10, 0, 0}, 2));
    for (GravitySource& f : s) f.field.strength = 10;
    // 近い方だけ (既定): 真ん中を越えると向きが入れ替わる。
    CHECK(Near(GravityAt(s, {1, 0, 0}, kGravity).gravity, {10, 0, 0}));
    CHECK(Near(GravityAt(s, {-1, 0, 0}, kGravity).gravity, {-10, 0, 0}));
    // 距離で混ぜる: 重み 1 / 距離²。
    for (GravitySource& f : s) f.field.blend = GravityBlend::Distance;
    const float wl = 1 / 121.f, wr = 1 / 81.f;
    CHECK(Near(GravityAt(s, {1, 0, 0}, kGravity).gravity, {10 * (wr - wl) / (wr + wl), 0, 0}));
    CHECK(Near(GravityAt(s, {0.001f, 0, 0}, kGravity).gravity, GravityAt(s, {-0.001f, 0, 0}, kGravity).gravity, 0.01f));
    CHECK(Len(GravityAt(s, {0, 0, 0}, kGravity).gravity) < 1e-3f);
    CHECK(GravityAt(s, {1, 0, 0}, kGravity).entity == 2);  // (どの場から: 一番近い場)
    // 足す: そのまま足す (真ん中から外れた所は下向きが残る)。
    for (GravitySource& f : s) f.field.blend = GravityBlend::Add;
    CHECK(Near(GravityAt(s, {1, 0, 0}, kGravity).gravity, {0, 0, 0}));
    const GravitySample above = GravityAt(s, {0, 5, 0}, kGravity);
    CHECK(Near(above.gravity.x, 0) && above.gravity.y < -8);
    // 一番近い場の欄で決まる: 近い右が「近い方だけ」なら、左が「足す」でも右だけ。
    s[1].field.blend = GravityBlend::Nearest;
    CHECK(Near(GravityAt(s, {1, 0, 0}, kGravity).gravity, {10, 0, 0}));
    // 優先度の違う場は混ぜない (大きい方だけ)。
    for (GravitySource& f : s) f.field.blend = GravityBlend::Distance;
    s[0].field.priority = 1;
    CHECK(Near(GravityAt(s, {1, 0, 0}, kGravity).gravity, {-10, 0, 0}));
}

// G3: 境目でなめらかに。縁の手前の幅で、場の割合が 1 → 0 になり、残りはその場が無いときの重力 (シーン・ほかの場)。
RM_TEST(Gravity_EdgeBlend) {
    GravityField f = Field(GravityShape::Point, GravityReach::Sphere, 10);
    f.edgeBlend = 2;
    std::vector<GravitySource> s{Placed(f, {0, 0, 0})};
    CHECK(Near(DepthInside(s[0], {0, 9, 0}), 1) && Near(EdgeShare(s[0], {0, 9, 0}), 0.5f));
    CHECK(Near(EdgeShare(s[0], {0, 5, 0}), 1) && Near(EdgeShare(s[0], {0, 10.5f, 0}), 0));
    // 縁から 1 m (割合 0.5): 場 (下へ 9.81) とシーンの重力 (下へ 9.81) の半分ずつ。横では向きが混ざる。
    CHECK(Near(GravityAt(s, {9, 0, 0}, kGravity).gravity, {-9.81f * 0.5f, -9.81f * 0.5f, 0}));
    CHECK(Near(GravityAt(s, {5, 0, 0}, kGravity).gravity, {-9.81f, 0, 0}));
    // 縁の外へ出る所で、シーンの重力へつながる。
    CHECK(Near(GravityAt(s, {9.999f, 0, 0}, kGravity).gravity, kGravity, 0.02f));
    // 幅 0 (既定)・どこまでも: 割合はいつも 1。
    s[0].field.edgeBlend = 0;
    CHECK(Near(EdgeShare(s[0], {0, 9.9f, 0}), 1));
    s[0].field.edgeBlend = 2, s[0].field.reach = GravityReach::Everywhere;
    CHECK(Near(EdgeShare(s[0], {0, 100, 0}), 1));
    s[0].field.reach = GravityReach::Sphere;
    // 箱とカプセルの縁までの距離。
    GravitySource box = Placed(Field(GravityShape::Direction, GravityReach::Box), {0, 0, 0});
    CHECK(Near(DepthInside(box, {9, 2, 0}), 1));  // (箱の大きさ 20: 半分 10)
    GravityField capsule = Field(GravityShape::Line, GravityReach::Capsule, 2);
    capsule.height = 10;
    CHECK(Near(DepthInside(Placed(capsule, {0, 0, 0}), {1.5f, 0, 0}), 0.5f) && Near(DepthInside(Placed(capsule, {0, 0, 0}), {0, 4.5f, 0}), 0.5f));
    // 重なった 2 つの星: 近い方の縁の幅の中では、残りが遠い方の星へ (シーンの重力ではなく)。
    GravityField other = Field(GravityShape::Point, GravityReach::Sphere, 30);
    s.push_back(Placed(other, {20, 0, 0}, 2));
    const GravitySample mid = GravityAt(s, {9, 0, 0}, kGravity);
    CHECK(Near(mid.gravity, {-9.81f * 0.5f + 9.81f * 0.5f, 0, 0}) && mid.entity == 1);
    // 引き寄せるの場も、幅の中では割合だけ足す。
    GravityField pull = Field(GravityShape::Direction, GravityReach::Sphere, 10);
    pull.work = GravityWork::Pull, pull.direction = {0, 0, 1}, pull.strength = 2, pull.edgeBlend = 2;
    std::vector<GravitySource> only{Placed(pull, {0, 0, 0}, 3)};
    CHECK(Near(GravityAt(only, {0, 9, 0}, kGravity).gravity, {0, -9.81f * 0.5f, 1}));
}

// シーンから集める: 切ってある物・有効がオフの場は入れない。位置・向き・大きさは親から (2D の物の場は Gravity_World_2DFieldsOnly2D)。
RM_TEST(Gravity_SourcesOfScene) {
    Scene s = NewScene();
    const int parent = s.Create("親");
    Add<space3d::Transform>(s, parent).position = {10, 0, 0};
    const int a = s.Create("場", parent);
    Add<space3d::Transform>(s, a).position = {0, 2, 0};
    Add<GravityField>(s, a);
    const int off = s.Create("切った場");
    Add<space3d::Transform>(s, off);
    Add<GravityField>(s, off).enabled = false;
    const int hidden = s.Create("隠した物");
    Add<space3d::Transform>(s, hidden);
    Add<GravityField>(s, hidden);
    s.Find(hidden)->data.active = false;
    const std::vector<GravitySource> found = GravitySourcesOf(s);
    CHECK(found.size() == 1 && found[0].entity == a && Near(found[0].position, {10, 2, 0}));
    CHECK(HasGravityFields(s));
}

// --- 物理の世界 (Play と同じ Step) -----------------------------------------------------------------------------

// 球の星に落ちる: 横に置いた玉も、星の中心へ落ちて表面に止まる (シーンの下向きの重力は消える)。
RM_TEST(Gravity_World_BallsFallOntoPlanet) {
    Scene s = NewScene();
    Planet(s, {0, 0, 0}, 2, GravityShape::Point, 15);
    const int side = Ball(s, {6, 0, 0});
    const int below = Ball(s, {0, -6, 0});
    const int far = Ball(s, {40, 0, 0});  // (範囲の外: シーンの重力で下へ)
    PhysicsWorld w;
    Run(w, s, 240);
    CHECK(Near(Len(At(s, side)), 2.25f, 0.05f) && Near(At(s, side).y, 0, 0.05f));
    CHECK(Near(At(s, below).y, -2.25f, 0.05f));
    CHECK(At(s, far).y < -20);
    CHECK(Near(w.GravityAt(s, {0, 5, 0}).gravity, {0, -9.81f, 0}, 1e-3f) && w.GravityAt(s, {0, 5, 0}).from == GravityFrom::Point);
}

// 面: 箱の星の、一番近い面へ落ちる (上に置けば真下・横に置けば真横)。
RM_TEST(Gravity_World_SurfaceOfBoxPlanet) {
    Scene s = NewScene();
    const int planet = s.Create("箱の星");
    Add<space3d::Transform>(s, planet);
    Add<Collider>(s, planet).size = {4, 4, 4};
    GravityField& f = Add<GravityField>(s, planet);
    f.shape = GravityShape::Surface;
    f.radius = 15;
    const int top = Ball(s, {1.2f, 6, 0.5f});
    const int side = Ball(s, {6, 1, 0});
    PhysicsWorld w;
    Run(w, s, 240);
    CHECK(Near(At(s, top).y, 2.25f, 0.05f) && Near(At(s, top).x, 1.2f, 0.05f));
    CHECK(Near(At(s, side).x, 2.25f, 0.05f) && Near(At(s, side).y, 1, 0.05f));
    const GravitySample g = w.GravityAt(s, {1, 5, 0});
    CHECK(Near(g.gravity, {0, -9.81f, 0}, 1e-3f) && g.from == GravityFrom::Surface);
}

// 場を切ると、止まっていた物も起きてシーンの重力で落ちる (スクリプトの部分 版 7 から)。
RM_TEST(Gravity_World_SwitchThroughScriptPart) {
    Scene s = NewScene();
    const int ceiling = s.Create("天井の場");
    Add<space3d::Transform>(s, ceiling);
    GravityField& f = Add<GravityField>(s, ceiling);
    f.shape = GravityShape::Direction;
    f.direction = {0, 1, 0};  // 上へ落ちる部屋
    f.reach = GravityReach::Box;
    f.size = {20, 20, 20};
    const int roof = s.Create("屋根");
    Add<space3d::Transform>(s, roof).position = {0, 5.5f, 0};
    Add<Collider>(s, roof).size = {20, 1, 20};
    const int ball = Ball(s, {0, 0, 0});
    PhysicsWorld w;
    Run(w, s, 180);
    CHECK(Near(At(s, ball).y, 4.75f, 0.05f));
    game_production::ScriptWorld world;
    world.scene = &s;
    const auto& part = ScriptPhysicsPart7();
    CHECK(std::string(part.name) == RM_PART_PHYSICS && part.version == RM_PART_PHYSICS_VERSION7);
    const auto* api = static_cast<const RmPhysicsApi7*>(part.table);
    const float p[3] = {0, 0, 0};
    float g[3];
    uint64_t from = 0;
    CHECK(api->gravityAt(&world, p, g, &from) == RM_GRAVITY_FROM_DIRECTION && Near(g[1], 9.81f) && from == static_cast<uint64_t>(ceiling));
    CHECK(api->gravityFieldEnabled(&world, static_cast<uint64_t>(ceiling)) == 1);
    CHECK(api->setGravityFieldEnabled(&world, static_cast<uint64_t>(ceiling), 0) == 1);
    CHECK(api->gravityFieldEnabled(&world, static_cast<uint64_t>(ceiling)) == 0);
    CHECK(api->setGravityFieldEnabled(&world, static_cast<uint64_t>(ball), 0) == 0);  // (場の無い物)
    Run(w, s, 120);
    CHECK(At(s, ball).y < -5);
    CHECK(api->gravityAt(&world, p, g, &from) == RM_GRAVITY_FROM_SCENE && Near(g[1], -9.81f) && from == 0);
}

// --- 2D の重力の場 (G4) --------------------------------------------------------------------------------------------

namespace {

// 半径 `radius` の 2D の円の星 (中心 `at`) と、その重力の場 (点・範囲の半径 `reach`)。
int Planet2D(Scene& s, Vec2 at, float radius, float reach) {
    const int id = s.Create("星 (2D)");
    Add<space2d::Transform2D>(s, id).position = at;
    Collider2D& c = Add<Collider2D>(s, id);
    c.shape = Shape2D::Circle;
    c.radius = radius;
    GravityField& f = Add<GravityField>(s, id);
    f.shape = GravityShape::Point;
    f.radius = reach;
    return id;
}

}  // namespace

// 2D の物に付けた場は 2D の物だけに効く: 2D の玉は横の星へ落ちて面に止まり、3D の玉はシーンの重力のまま。
RM_TEST(Gravity_World_2DFieldsOnly2D) {
    Scene s = NewScene();
    Planet2D(s, {-6, 0}, 3, 10);
    const std::vector<GravitySource> sources = GravitySourcesOf(s);
    CHECK(sources.size() == 1 && sources[0].flat && Near(sources[0].position, {-6, 0, 0}));
    const int ball2 = s.Create("玉 (2D)");
    Add<space2d::Transform2D>(s, ball2).position = {0, 0};
    Collider2D& c = Add<Collider2D>(s, ball2);
    c.shape = Shape2D::Circle;
    c.radius = 0.25f;
    Add<Rigidbody>(s, ball2);
    const int ball3 = Ball(s, {2, 5, 0});  // (2D の場の範囲の中だが 3D の物。2D の形は奥へ伸びた形なので、星の上は避ける)
    PhysicsWorld w;
    CHECK(Near(w.GravityAt(s, {0, 0, 0}, true).gravity, {-9.81f, 0, 0}));
    CHECK(Near(w.GravityAt(s, {0, 0, 0}).gravity, kGravity));
    Run(w, s, 120);
    const Vec2 p2 = Get<space2d::Transform2D>(s, ball2).position;
    CHECK(Near(p2.x, -6 + 3 + 0.25f, 0.05f) && Near(p2.y, 0, 0.05f));  // 星の右の面に止まる
    const Vec3 p3 = At(s, ball3);
    CHECK(Near(p3.x, 2, 1e-3f) && p3.y < 0);  // まっすぐ下へ落ち続ける
    // スクリプトの部分 版 8: GravityAt2D。
    game_production::ScriptWorld world;
    world.scene = &s;
    const auto* api = static_cast<const RmPhysicsApi8*>(ScriptPhysicsPart8().table);
    const float at[2] = {0, 0};
    float g[2] = {0, 0};
    uint64_t field = 0;
    CHECK(api->gravityAt2D(&world, at, g, &field) == RM_GRAVITY_FROM_POINT && Near(g[0], -9.81f) && Near(g[1], 0) && field == 1);
}

// 2D のキャラクターが丸い星を一周する: 歩きの x は上の右へ。足は星の面から離れず、Transform 2D の上 (Y) は外を向く。
RM_TEST(Gravity_World_2DCharacterWalksAround) {
    Scene s = NewScene();
    Planet2D(s, {0, 0}, 5, 20);
    const int ch = s.Create("キャラクター (2D)");
    Add<space2d::Transform2D>(s, ch).position = {0, 5.05f};
    Add<Character>(s, ch);
    PhysicsWorld w;
    Run(w, s, 60);
    CHECK(w.Grounded(ch));
    bool bottom = false, back = false;
    float lo = 100, hi = 0;
    for (int i = 0; i < 60 * 15 && !back; ++i) {
        w.Move(s, ch, {4, 0, 0});
        w.Step(s, kStep, kGravity, nullptr, nullptr);
        const Vec2 p = Get<space2d::Transform2D>(s, ch).position;
        const float d = std::sqrt(p.x * p.x + p.y * p.y);
        lo = std::min(lo, d), hi = std::max(hi, d);
        if (p.y < -4.8f) bottom = true;
        if (bottom && p.y > 4.8f) back = true;
    }
    CHECK(bottom && back);
    CHECK(lo > 4.9f && hi < 5.3f);
    // 右の面へ回って止まる: 上は外 (+X)。体の回転も (上 (0, 1) を反時計回りに回すと (-sin, cos))。
    for (int i = 0; i < 60 * 4; ++i) {
        w.Move(s, ch, {4, 0, 0});
        w.Step(s, kStep, kGravity, nullptr, nullptr);
        const Vec2 p = Get<space2d::Transform2D>(s, ch).position;
        if (p.x > 4.9f) break;
    }
    w.Move(s, ch, {0, 0, 0});
    Run(w, s, 30);
    const Vec2 p = Get<space2d::Transform2D>(s, ch).position;
    const float d = std::sqrt(p.x * p.x + p.y * p.y);
    const Vec2 out{p.x / d, p.y / d};
    const auto up = w.CharacterUp(ch);
    CHECK(up && Near(up->z, 0, 1e-4f) && up->x * out.x + up->y * out.y > 0.98f);
    const float r = Get<space2d::Transform2D>(s, ch).rotation * 3.14159265f / 180;
    CHECK(-std::sin(r) * out.x + std::cos(r) * out.y > 0.98f);
}

// 左右に裏返したキャラクター (大きさ X が負: 簡易移動が向きを変えるやり方) も、体の上が外を向き、裏返しはそのまま。
RM_TEST(Gravity_World_2DMirroredCharacterTurnsUp) {
    Scene s = NewScene();
    Planet2D(s, {0, 0}, 5, 20);
    const int ch = s.Create("キャラクター (2D)");
    auto& t = Add<space2d::Transform2D>(s, ch);
    t.position = {5.05f, 0};
    t.scale = {-1, 1};
    Add<Character>(s, ch);
    PhysicsWorld w;
    Run(w, s, 90);
    const auto& at = Get<space2d::Transform2D>(s, ch);
    CHECK(Near(at.position.x, 5, 0.1f) && Near(at.position.y, 0, 0.1f));
    CHECK(at.scale.x < 0 && at.scale.y > 0);
    const float r = at.rotation * 3.14159265f / 180;
    CHECK(Near(-std::sin(r), 1, 0.02f) && Near(std::cos(r), 0, 0.02f));  // 上 (0, 1) を回すと +X
}

