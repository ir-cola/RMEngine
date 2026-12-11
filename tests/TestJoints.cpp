// 物理の関節 (docs/PHYSICS_JOINTS.md。部品「関節」= plugins/rm_engine/physics/runtime/Joint.h) のテスト:
//   ヒンジの振り子が振れて長さを保つ・固定は向きと距離を保つ・ばねは長さの近くで落ち着く (硬さ 0 は棒)・
//   制限 (ヒンジ・スライダー)・モーター (速さ・目標・スクリプトから変える)・壊れる (OnJointBreak・broken・Break)・
//   つないだ物どうしでぶつからない・2D のヒンジは平面の中 (玉の関節もヒンジ)・作らない関節 (コンソールに 1 回)・
//   部品を外すと消える・スクリプトの API (版 3)。

#include "Test.h"

#include "base/Log.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/physics/runtime/Joint.h"
#include "rm_engine/physics/runtime/JointMath.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/physics/runtime/Register.h"
#include "rm_engine/physics/runtime/Shapes.h"
#include "rm_engine/physics/runtime/sdk/RMPhysicsAbi.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::physics;
using game_production::Scene;
using game_production::SystemEvent;

namespace {

constexpr float kStep = 1.f / 60.f;
const Vec3 kGravity{0, -9.81f, 0};

bool Near(float a, float b, float eps) { return std::fabs(a - b) < eps; }
float Dist(Vec3 a, Vec3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }

Scene NewScene() {
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<Rigidbody>(),
                         &reflect::TypeOf<Collider>(), &reflect::TypeOf<Collider2D>(), &reflect::TypeOf<Joint>()},
                        {&reflect::TypeOf<Joint>()});
    return s;
}

template <class T>
T& Get(Scene& s, int id, size_t nth = 0) {
    return *static_cast<T*>(s.Find(id)->FindComponent(reflect::TypeOf<T>().name, nth)->value.Get());
}

template <class T>
T& Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return Get<T>(s, id, s.Find(id)->CountComponents(reflect::TypeOf<T>().name) - 1);
}

// `at` にある 3D の箱 (`size`)。motion 無し: 剛体無し (動かない)。重力の倍率 `gravity`。
int Box3(Scene& s, const char* name, Vec3 at, Vec3 size, std::optional<Motion> motion, float gravity = 1.f) {
    const int id = s.Create(name);
    Add<space3d::Transform>(s, id).position = at;
    Add<Collider>(s, id).size = size;
    if (motion) {
        Rigidbody& rb = Add<Rigidbody>(s, id);
        rb.motion = *motion;
        rb.gravityScale = gravity;
    }
    return id;
}

// 2D の箱 (Transform 2D + コライダー (2D) + 動く剛体)。
int Box2(Scene& s, const char* name, Vec2 at, Vec2 size) {
    const int id = s.Create(name);
    Add<space2d::Transform2D>(s, id).position = at;
    Add<Collider2D>(s, id).size = size;
    Add<Rigidbody>(s, id).motion = Motion::Dynamic;
    return id;
}

Joint& AddJoint(Scene& s, int id, JointKind kind, int other = 0) {
    Joint& j = Add<Joint>(s, id);
    j.kind = kind;
    j.other.id = static_cast<uint64_t>(other);
    return j;
}

Vec3 At(Scene& s, int id) { return Get<space3d::Transform>(s, id).position; }

void Run(PhysicsWorld& w, Scene& s, int steps, std::vector<SystemEvent>* events = nullptr) {
    for (int i = 0; i < steps; ++i) w.Step(s, kStep, kGravity, nullptr, nullptr, nullptr, events);
}

// その間に出た警告 (物理: ...) を集める。
struct Warnings {
    std::mutex mu;
    std::vector<std::string> lines;
    int sink = 0;
    Warnings() {
        sink = log::AddSink([this](const log::Entry& e) {
            if (e.level != log::Level::Warn) return;
            std::lock_guard lock(mu);
            lines.push_back(e.text);
        });
    }
    ~Warnings() { log::RemoveSink(sink); }
    int Count(std::string_view part) {
        std::lock_guard lock(mu);
        return static_cast<int>(std::count_if(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; }));
    }
};

}  // namespace

// --- 枠 (純粋): 3D と 2D の物から見た点をワールドに ---------------------------------------------------
RM_TEST(Joints_FrameOfPlace) {
    space3d::Transform t;
    t.position = {1, 2, 3};
    t.rotation = {0, 0, 90};
    t.scale = {2, 2, 2};
    const JointFrame f = JointFrameOf(space3d::WorldMatrix(space3d::Mat4{}, t));
    const Vec3 p = ToWorldPoint(f, {1, 0, 0});  // (Z まわりに 90 度: +X は +Y へ。大きさ 2)
    CHECK(Near(p.x, 1, 1e-4f) && Near(p.y, 4, 1e-4f) && Near(p.z, 3, 1e-4f));
    const auto d = ToWorldDirection(f, {1, 0, 0});
    CHECK(d && Near(d->y, 1, 1e-4f));
    space2d::Transform2D t2;
    t2.position = {5, 6};
    t2.rotation = 90;
    const JointFrame f2 = JointFrameOf(space2d::WorldMatrix(space2d::Mat3{}, t2));
    const Vec3 q = ToWorldPoint(f2, {1, 0, 0});
    CHECK(Near(q.x, 5, 1e-4f) && Near(q.y, 7, 1e-4f) && Near(q.z, 0, 1e-6f));
    CHECK(Near(f2.z.z, 1, 1e-6f));
}

// --- ヒンジの振り子: 世界の点のまわりに振れ、点からの距離を保つ ---------------------------------------------
RM_TEST(Joints_HingePendulumSwingsAndKeepsDistance) {
    Scene s = NewScene();
    const int bob = Box3(s, "おもり", {2, 5, 0}, {0.2f, 0.2f, 0.2f}, Motion::Dynamic);
    Joint& j = AddJoint(s, bob, JointKind::Hinge);
    j.anchor = {-2, 0, 0};  // (ワールドの 0, 5, 0)
    j.axis = {0, 0, 1};
    PhysicsWorld w;
    Run(w, s, 1);
    CHECK(w.Joints() == 1 && w.JointActive(bob, 0));
    float lowest = 5, worst = 0;
    for (int i = 0; i < 60; ++i) {
        Run(w, s, 1);
        lowest = std::min(lowest, At(s, bob).y);
        worst = std::max(worst, std::fabs(Dist(At(s, bob), {0, 5, 0}) - 2));
    }
    CHECK(lowest < 3.5f);  // 振れて下りた
    CHECK(worst < 0.05f);  // 長さ (2) を保つ
    CHECK(Near(At(s, bob).z, 0, 0.01f));  // 軸 (Z) のまわりにだけ
    const auto angle = w.JointAngle(bob, 0);
    CHECK(angle && std::fabs(*angle) > 20);  // (+X から下へ: Z まわりに -)
    CHECK(angle && *angle < 0);
    CHECK(!w.JointPosition(bob, 0));  // (スライダーではない)
}

// --- 固定: 2 つの物の距離と向きの違いを保つ (床に落ちて傾いても) ----------------------------------------------
RM_TEST(Joints_FixedKeepsRelativePose) {
    Scene s = NewScene();
    Box3(s, "床", {0, -0.5f, 0}, {20, 1, 20}, std::nullopt);
    const int a = Box3(s, "A", {0, 2, 0}, {1, 1, 1}, Motion::Dynamic);
    const int b = Box3(s, "B", {1.2f, 2.5f, 0}, {0.5f, 0.5f, 0.5f}, Motion::Dynamic);
    AddJoint(s, b, JointKind::Fixed, a);
    PhysicsWorld w;
    Run(w, s, 120);
    CHECK(w.Joints() == 1);
    CHECK(At(s, a).y < 1.f);  // 落ちた
    CHECK(Near(Dist(At(s, a), At(s, b)), std::sqrt(1.2f * 1.2f + 0.5f * 0.5f), 0.03f));
    const Vec3 ra = Get<space3d::Transform>(s, a).rotation, rb = Get<space3d::Transform>(s, b).rotation;
    CHECK(Near(ra.x, rb.x, 1.f) && Near(ra.y, rb.y, 1.f) && Near(ra.z, rb.z, 1.f));
    CHECK(std::fabs(ra.z) > 2);  // B の重さで傾いた (それでも向きの違いは 0 のまま)
}

// --- ばね: 長さの近くで落ち着く。長さ 0 は始めの距離、硬さ 0 は棒 -------------------------------------------------
RM_TEST(Joints_SpringSettlesNearLength) {
    Scene s = NewScene();
    const int box = Box3(s, "ばねの箱", {0, 3, 0}, {0.3f, 0.3f, 0.3f}, Motion::Dynamic);
    Joint& j = AddJoint(s, box, JointKind::Spring);
    j.otherAnchor = {0, 5, 0};  // (相手は世界: ワールドの位置)
    j.length = 1.5f;
    j.stiffness = 4;
    j.damping = 0.8f;
    // 棒: 始めの距離 (2) を保つ。横へ動かしても。
    const int rod = Box3(s, "棒の箱", {4, 3, 0}, {0.3f, 0.3f, 0.3f}, Motion::Dynamic);
    Joint& r = AddJoint(s, rod, JointKind::Spring);
    r.otherAnchor = {4, 5, 0};
    r.length = 0;
    r.stiffness = 0;
    PhysicsWorld w;
    Run(w, s, 1);
    CHECK(w.SetVelocity(s, rod, {3, 0, 0}));
    float worstRod = 0;
    for (int i = 0; i < 240; ++i) {
        Run(w, s, 1);
        worstRod = std::max(worstRod, std::fabs(Dist(At(s, rod), {4, 5, 0}) - 2));
    }
    CHECK(Near(Dist(At(s, box), {0, 5, 0}), 1.5f, 0.06f));  // (重さで少し伸びる: g / (2π·4)² ≈ 0.016)
    CHECK(worstRod < 0.05f);
    CHECK(std::fabs(At(s, rod).x - 4) > 0.2f);  // 振れた
}

// --- 制限: ヒンジは度で、スライダーは長さで (Play の始めが 0) ---------------------------------------------------
RM_TEST(Joints_LimitsRespected) {
    Scene s = NewScene();
    const int door = Box3(s, "扉", {0.5f, 1, 0}, {1, 2, 0.1f}, Motion::Dynamic, 0);
    Joint& h = AddJoint(s, door, JointKind::Hinge);
    h.anchor = {-0.5f, 0, 0};
    h.axis = {0, 1, 0};
    h.limit = true;
    h.limitMin = -10;
    h.limitMax = 30;
    h.motor = JointMotor::Speed;
    h.motorSpeed = 180;
    h.motorStrength = 500;
    const int drawer = Box3(s, "引き出し", {5, 1, 0}, {0.5f, 0.5f, 0.5f}, Motion::Dynamic, 0);
    Joint& d = AddJoint(s, drawer, JointKind::Slider);
    d.axis = {1, 0, 0};
    d.limit = true;
    d.limitMin = 0;
    d.limitMax = 1;
    d.motor = JointMotor::Speed;
    d.motorSpeed = 3;
    d.motorStrength = 500;
    PhysicsWorld w;
    float most = 0, far = 0;
    for (int i = 0; i < 90; ++i) {
        Run(w, s, 1);
        most = std::max(most, w.JointAngle(door, 0).value_or(0));
        far = std::max(far, w.JointPosition(drawer, 0).value_or(0));
    }
    // 上 30 度で止まる (速く当たると少し行き過ぎて戻る: Jolt の制限は当たってから止める)
    CHECK(most > 25 && most < 36);
    CHECK(Near(*w.JointAngle(door, 0), 30, 2));
    CHECK(far > 0.9f && far < 1.03f);  // 上 1 で止まる
    CHECK(Near(At(s, drawer).x, 6, 0.05f) && Near(At(s, drawer).y, 1, 0.01f));
    // 逆に回すと下 -10 度で止まる。
    CHECK(w.SetJointMotor(s, door, 0, JointMotor::Speed, -180));
    Run(w, s, 90);
    CHECK(Near(*w.JointAngle(door, 0), -10, 2));
}

// --- モーター: 目標へ動かす (スクリプトから目標を変えても) ---------------------------------------------------------
RM_TEST(Joints_MotorReachesTarget) {
    Scene s = NewScene();
    const int wheel = Box3(s, "回る板", {0, 1, 0}, {2, 0.2f, 0.2f}, Motion::Dynamic, 0);
    Joint& h = AddJoint(s, wheel, JointKind::Hinge);
    h.axis = {0, 0, 1};
    h.motor = JointMotor::Target;
    h.motorTarget = 45;
    h.motorStrength = 1000;
    const int lift = Box3(s, "台", {4, 1, 0}, {1, 0.2f, 1}, Motion::Dynamic);
    Joint& d = AddJoint(s, lift, JointKind::Slider);
    d.axis = {0, 1, 0};
    d.motor = JointMotor::Target;
    d.motorTarget = 0.5f;
    d.motorStrength = 1000;  // (重力に勝つ)
    PhysicsWorld w;
    Run(w, s, 150);
    CHECK(Near(w.JointAngle(wheel, 0).value_or(0), 45, 2));
    CHECK(Near(w.JointPosition(lift, 0).value_or(0), 0.5f, 0.03f));
    CHECK(Near(At(s, lift).y, 1.5f, 0.03f));
    CHECK(Near(Get<space3d::Transform>(s, wheel).rotation.z, 45, 2));  // (角度は Transform の回転と同じ向き)
    // スクリプトから目標を変える (部品の値も変わる)。
    CHECK(w.SetJointMotor(s, wheel, 0, JointMotor::Target, -20));
    CHECK(Get<Joint>(s, wheel).motorTarget == -20 && Get<Joint>(s, wheel).motor == JointMotor::Target);
    CHECK(w.SetJointMotor(s, lift, 0, JointMotor::Target, 0));
    Run(w, s, 150);
    CHECK(Near(w.JointAngle(wheel, 0).value_or(0), -20, 2));
    CHECK(Near(At(s, lift).y, 1, 0.03f));
    // 速さで動かす: 回り続ける。
    CHECK(w.SetJointMotor(s, wheel, 0, JointMotor::Speed, 90));
    const float before = *w.JointAngle(wheel, 0);
    Run(w, s, 30);
    CHECK(*w.JointAngle(wheel, 0) - before > 30);
    CHECK(!w.SetJointMotor(s, wheel, 5, JointMotor::Speed, 1));  // (そんな関節は無い)
}

// --- 壊れる: 壊れる力を超えると外れ、OnJointBreak (両方の物に)・broken。Break は知らせない --------------------------------
RM_TEST(Joints_BreakFiresEventAndSetsBroken) {
    Scene s = NewScene();
    const int hook = Box3(s, "フック", {0, 5, 0}, {0.2f, 0.2f, 0.2f}, std::nullopt);  // (動かない物)
    const int heavy = Box3(s, "重い箱", {0, 4, 0}, {0.5f, 0.5f, 0.5f}, Motion::Dynamic);
    Get<Rigidbody>(s, heavy).mass = 10;  // 98 N
    Joint& weak = AddJoint(s, heavy, JointKind::Ball, hook);
    weak.anchor = {0, 1, 0};
    weak.breakForce = 50;
    const int light = Box3(s, "軽い箱", {3, 4, 0}, {0.5f, 0.5f, 0.5f}, Motion::Dynamic);  // 1 kg = 9.8 N
    Joint& strong = AddJoint(s, light, JointKind::Ball);
    strong.anchor = {0, 1, 0};
    strong.breakForce = 50;
    PhysicsWorld w;
    std::vector<SystemEvent> events;
    Run(w, s, 10, &events);
    CHECK(Get<Joint>(s, heavy).broken && !Get<Joint>(s, light).broken);
    CHECK(w.Joints() == 1 && !w.JointActive(heavy, 0) && w.JointActive(light, 0));
    int self = 0, other = 0;
    for (const SystemEvent& e : events) {
        if (e.name != kJointBreakEvent) continue;
        if (e.target == heavy && e.text == "self" && e.entity == hook && e.number == 0) ++self;
        if (e.target == hook && e.text == "other" && e.entity == heavy && e.number == 0) ++other;
    }
    CHECK(self == 1 && other == 1 && events.size() == 2);  // (1 回だけ)
    Run(w, s, 30, &events);
    CHECK(At(s, heavy).y < 3);  // 落ちた
    CHECK(Near(Dist(At(s, light), {3, 5, 0}), 1, 0.05f));  // (強い方はそのまま)
    CHECK(PhysicsWorld::JointBroken(s, heavy, 0) == std::optional<bool>(true));
    CHECK(!PhysicsWorld::JointBroken(s, heavy, 1));
    // スクリプトから外す: 知らせない。2 度目は false。
    events.clear();
    CHECK(w.BreakJoint(s, light, 0));
    CHECK(!w.BreakJoint(s, light, 0));
    Run(w, s, 5, &events);
    CHECK(events.empty() && w.Joints() == 0 && Get<Joint>(s, light).broken);
}

// --- つないだ物どうしでぶつかる: 切 (ふつう) だと通り抜け、入れるとぶつかる -------------------------------------------------
RM_TEST(Joints_CollideConnectedFilter) {
    Scene s = NewScene();
    // 床にスライダー (縦) でつないだ箱。床と箱の間はぶつからないので、床を抜けて落ちる。
    const int floor = Box3(s, "床", {0, -0.5f, 0}, {4, 1, 4}, std::nullopt);
    const int box = Box3(s, "箱", {0, 0.5f, 0}, {1, 1, 1}, Motion::Dynamic);
    AddJoint(s, box, JointKind::Slider, floor).axis = {0, 1, 0};
    // 別の床とその上の箱 (つないで、ぶつかるを入れる): 床の上に止まる。
    const int floor2 = Box3(s, "床2", {10, -0.5f, 0}, {4, 1, 4}, std::nullopt);
    const int box2 = Box3(s, "箱2", {10, 0.5f, 0}, {1, 1, 1}, Motion::Dynamic);
    Joint& j2 = AddJoint(s, box2, JointKind::Slider, floor2);
    j2.axis = {0, 1, 0};
    j2.collideConnected = true;
    // つないでいない箱は、つないだ床に当たる (外すのは組だけ)。
    const int loose = Box3(s, "ふつうの箱", {1.5f, 0.5f, 1.5f}, {0.5f, 0.5f, 0.5f}, Motion::Dynamic);
    PhysicsWorld w;
    Run(w, s, 60);
    CHECK(At(s, box).y < -1);
    CHECK(Near(At(s, box2).y, 0.5f, 0.05f));
    CHECK(Near(At(s, loose).y, 0.25f, 0.05f));
    // 関節が外れると、またぶつかる (箱2 を床の上で外しても止まったまま。抜けた箱は戻らない: 位置だけ確かめる)。
    CHECK(w.BreakJoint(s, box2, 0));
    Run(w, s, 30);
    CHECK(Near(At(s, box2).y, 0.5f, 0.05f));
}

// --- 2D: ヒンジの軸はいつも奥行き (軸の欄が Y でも)。玉の関節もヒンジ。スライダーは平面の中 ---------------------------------
RM_TEST(Joints_2DHingeStaysInPlane) {
    Scene s = NewScene();
    const int bob = Box2(s, "2D のおもり", {2, 5}, {0.2f, 0.2f});
    Joint& j = AddJoint(s, bob, JointKind::Hinge);
    j.anchor = {-2, 0, 0};
    j.axis = {0, 1, 0};  // (2D では使わない)
    const int ball = Box2(s, "2D の玉", {6, 5}, {0.2f, 0.2f});
    Joint& b = AddJoint(s, ball, JointKind::Ball);
    b.anchor = {-2, 0, 0};
    b.coneAngle = 30;  // (2D: 両側に 30 度まで)
    const int slide = Box2(s, "2D の台", {10, 5}, {0.5f, 0.5f});
    Joint& d = AddJoint(s, slide, JointKind::Slider);
    d.axis = {1, 1, 1};  // (Z は捨てて、X-Y の 45 度)
    PhysicsWorld w;
    float worst = 0, lowest = 5, swing = 0;
    for (int i = 0; i < 60; ++i) {
        Run(w, s, 1);
        const Vec2 p = Get<space2d::Transform2D>(s, bob).position;
        worst = std::max(worst, std::fabs(Dist({p.x, p.y, 0}, {0, 5, 0}) - 2));
        lowest = std::min(lowest, p.y);
        swing = std::min(swing, w.JointAngle(ball, 0).value_or(0));
    }
    CHECK(w.Joints() == 3);
    CHECK(lowest < 3.5f && worst < 0.05f);
    CHECK(w.JointAngle(bob, 0).has_value());
    CHECK(swing < -25 && swing > -45);  // 玉の関節 (ヒンジ) は 30 度で止まる (振れて当たると少し行き過ぎて戻る)
    Run(w, s, 120);
    CHECK(Near(w.JointAngle(ball, 0).value_or(0), -30, 1.5f));
    const Vec2 q = Get<space2d::Transform2D>(s, slide).position;
    CHECK(q.y < 4 && Near(q.x - 10, q.y - 5, 0.05f));  // 45 度の線の上を滑り落ちた
}

// --- 作らない関節: 相手が無い・相手が自分・剛体が無い・どちらも動かない。コンソールに 1 回ずつ -----------------------------------
RM_TEST(Joints_SkippedJointsTellOnce) {
    Warnings warnings;
    Scene s = NewScene();
    const int a = Box3(s, "相手が無い", {0, 0, 0}, {1, 1, 1}, Motion::Dynamic, 0);
    AddJoint(s, a, JointKind::Fixed, 9999);
    const int b = Box3(s, "相手が自分", {3, 0, 0}, {1, 1, 1}, Motion::Dynamic, 0);
    AddJoint(s, b, JointKind::Fixed, b);
    const int c = s.Create("剛体が無い");
    Add<space3d::Transform>(s, c);
    AddJoint(s, c, JointKind::Hinge);
    const int d = Box3(s, "動かない", {6, 0, 0}, {1, 1, 1}, Motion::Static);
    AddJoint(s, d, JointKind::Hinge);
    const int e = Box3(s, "相手に剛体が無い", {9, 0, 0}, {1, 1, 1}, Motion::Dynamic, 0);
    AddJoint(s, e, JointKind::Hinge, c);
    const int ok = Box3(s, "よい", {12, 0, 0}, {1, 1, 1}, Motion::Dynamic, 0);
    AddJoint(s, ok, JointKind::Hinge, d);  // (動かない物とつなぐのはよい: 扉の枠)
    PhysicsWorld w;
    Run(w, s, 5);
    CHECK(w.Joints() == 1 && w.JointActive(ok, 0));
    CHECK(warnings.Count("「相手が無い」の関節 (番号 0) を作りません: つなぐ相手が見つかりません") == 1);
    CHECK(warnings.Count("「相手が自分」の関節 (番号 0) を作りません: つなぐ相手が自分です") == 1);
    CHECK(warnings.Count("「剛体が無い」の関節 (番号 0) を作りません") == 1);
    CHECK(warnings.Count("「動かない」の関節 (番号 0) を作りません: どちらも動く物ではありません") == 1);
    CHECK(warnings.Count("「相手に剛体が無い」の関節 (番号 0) を作りません: つなぐ相手に剛体") == 1);
}

// --- 部品・物が無くなると関節も消える。2 つ目の関節は番号 1 -----------------------------------------------------------
RM_TEST(Joints_RemovedWithComponentOrEntity) {
    Scene s = NewScene();
    const int left = Box3(s, "左の柱", {-2, 3, 0}, {0.2f, 0.2f, 0.2f}, std::nullopt);
    const int right = Box3(s, "右の柱", {2, 3, 0}, {0.2f, 0.2f, 0.2f}, std::nullopt);
    const int plank = Box3(s, "板", {0, 3, 0}, {4, 0.1f, 1}, Motion::Dynamic);
    AddJoint(s, plank, JointKind::Ball, left).anchor = {-2, 0, 0};
    AddJoint(s, plank, JointKind::Ball, right).anchor = {2, 0, 0};
    PhysicsWorld w;
    Run(w, s, 2);
    CHECK(w.Joints() == 2 && w.JointActive(plank, 0) && w.JointActive(plank, 1));
    Run(w, s, 30);
    CHECK(Near(At(s, plank).y, 3, 0.05f));  // 両端で吊られている
    s.Delete(std::vector<int>{right});
    Run(w, s, 1);
    CHECK(w.Joints() == 1 && w.JointActive(plank, 0) && !w.JointActive(plank, 1));
    CHECK(s.RemoveComponent(plank, reflect::TypeOf<Joint>().name, 1));  // (消えた右の柱への部品)
    Run(w, s, 1);
    CHECK(w.Joints() == 1 && w.JointActive(plank, 0));
    CHECK(s.RemoveComponent(plank, reflect::TypeOf<Joint>().name, 0));
    Run(w, s, 1);
    CHECK(w.Joints() == 0 && !w.JointActive(plank, 0));
}

// --- スクリプトの API (版 3: rm::Joint)。版 2 を先頭に持つ ---------------------------------------------------------
RM_TEST(Joints_ScriptApi) {
    RuntimeRegistry registry;
    registry.BeginPlugin(physics::kPluginId.Id());
    physics::RegisterRuntime(registry);
    registry.EndPlugin();
    const auto parts = game_production::ScriptApiParts(registry);
    const auto* v2 = static_cast<const RmPhysicsApi2*>(game_production::FindScriptApiPart(parts, RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION2));
    const auto* api = static_cast<const RmPhysicsApi3*>(game_production::FindScriptApiPart(parts, RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION3));
    CHECK(v2 != nullptr && api != nullptr);
    if (!v2 || !api) return;
    CHECK(api->v2.sphereCast == v2->sphereCast && api->v2.v1.addForce == v2->v1.addForce);

    Scene s = NewScene();
    const int door = Box3(s, "扉", {0.5f, 1, 0}, {1, 2, 0.1f}, Motion::Dynamic, 0);
    Joint& h = AddJoint(s, door, JointKind::Hinge);
    h.anchor = {-0.5f, 0, 0};
    h.motorStrength = 500;
    const int lift = Box3(s, "台", {4, 1, 0}, {1, 0.2f, 1}, Motion::Dynamic, 0);
    AddJoint(s, lift, JointKind::Slider).motorStrength = 500;
    game_production::ScriptWorld sw;
    sw.scene = &s;
    const uint64_t d = static_cast<uint64_t>(door), l = static_cast<uint64_t>(lift);
    float v = -1;
    CHECK(api->jointCount(&sw, d) == 1 && api->jointCount(&sw, 12345) == 0);
    CHECK(api->jointAngle(&sw, d, 0, &v) == 0 && v == 0);  // (まだ物理の中に無い)
    PhysicsWorld& w = WorldOf(s);
    w.Step(s, kStep, kGravity, nullptr, nullptr);
    CHECK(api->jointSetMotorTarget(&sw, d, 0, 60) == 1);
    CHECK(api->jointSetMotorSpeed(&sw, l, 0, 1) == 1);
    for (int i = 0; i < 90; ++i) w.Step(s, kStep, kGravity, nullptr, nullptr);
    CHECK(api->jointAngle(&sw, d, 0, &v) == 1 && Near(v, 60, 2));
    CHECK(api->jointPosition(&sw, l, 0, &v) == 1 && Near(v, 1.5f, 0.08f));
    CHECK(api->jointPosition(&sw, d, 0, &v) == 0);  // (ヒンジ)
    CHECK(api->jointBroken(&sw, d, 0) == 0);
    CHECK(api->jointBreak(&sw, d, 0) == 1 && api->jointBroken(&sw, d, 0) == 1 && api->jointBreak(&sw, d, 0) == 0);
    CHECK(api->jointBreak(&sw, d, 3) == 0 && api->jointSetMotorSpeed(&sw, d, 3, 1) == 0);
}
