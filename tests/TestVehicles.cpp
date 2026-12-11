// プラグイン 乗り物 (plugins/rm_engine/vehicles) のテスト: 純粋な計算 (PedalsFor・AxlesOf) と、物理の世界の中の車
// (Jolt の VehicleConstraint): 床に着いて止まる・アクセルで前へ走る・ハンドルの + で右へ曲がる・逆に押すとブレーキ・
// 物理が物体を作り直しても落ちない・タイヤの見た目が動く・スクリプトの表。

#include "Test.h"

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/vehicles/runtime/ScriptVehicle.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"
#include "rm_engine/vehicles/runtime/VehicleMath.h"
#include "rm_engine/vehicles/runtime/VehicleWorld.h"
#include "rm_engine/vehicles/runtime/sdk/RMVehicleAbi.h"

#include <cmath>
#include <vector>

using namespace rm;
using namespace rm::vehicles;
using game_production::Scene;

namespace {

constexpr float kStep = 1.f / 60.f;
const Vec3 kGravity{0, -9.81f, 0};

Scene NewScene() {
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<physics::Rigidbody>(), &reflect::TypeOf<physics::Collider>(),
                         &reflect::TypeOf<Vehicle>()});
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

// 大きな床 (動かない) と、その上 1 m に既定の車 (1500 kg・箱 1.8 x 0.8 x 4)。車の id を返す。
int CarOnFloor(Scene& s) {
    const int floor = s.Create("床");
    Add<space3d::Transform>(s, floor).position = {0, -0.5f, 0};
    Add<physics::Collider>(s, floor).size = {400, 1, 400};
    const int car = s.Create("車");
    Add<space3d::Transform>(s, car).position = {0, 1.0f, 0};
    Add<physics::Collider>(s, car).size = {1.8f, 0.8f, 4.0f};
    Add<physics::Rigidbody>(s, car).mass = 1500;
    Add<Vehicle>(s, car);
    return car;
}

void Run(Scene& s, int steps) {
    for (int i = 0; i < steps; ++i) {
        VehicleWorldOf(s).BeforeStep(s, kStep);
        physics::WorldOf(s).Step(s, kStep, kGravity, nullptr, nullptr);
        VehicleWorldOf(s).AfterStep(s);
    }
}

}  // namespace

RM_TEST(Vehicles_PedalsBrakeWhenPushingAgainstTheMotion) {
    float last = 0;
    Pedals p = PedalsFor(1, 0, 0, last);  // 止まっている: 前へ
    CHECK(p.forward == 1 && p.brake == 0 && last == 1);
    p = PedalsFor(-1, 0, 5, last);  // 前へ走っている時にバック: ブレーキ
    CHECK(p.forward == 0 && p.brake == 1 && last == 1);
    p = PedalsFor(-1, 0, 0.05f, last);  // ほぼ止まった: バックへ
    CHECK(p.forward == -1 && p.brake == 0 && last == -1);
    p = PedalsFor(0, 0.5f, 3, last);  // 離した: 前の向きは覚えたまま。ブレーキはそのまま
    CHECK(p.forward == 0 && p.brake == 0.5f && last == -1);
    p = PedalsFor(1, 0, -3, last);  // バックで走っている時に前: ブレーキ
    CHECK(p.forward == 0 && p.brake == 1);
}

RM_TEST(Vehicles_AxlesPairLeftAndRight) {
    const std::vector<Vec3> car{{-0.8f, 0, 1.3f}, {0.8f, 0, 1.3f}, {-0.8f, 0, -1.3f}, {0.8f, 0, -1.3f}};
    const std::vector<Axle> a = AxlesOf(car);
    CHECK(a.size() == 2);
    CHECK(a[0].left == 0 && a[0].right == 1);  // 前から
    CHECK(a[1].left == 2 && a[1].right == 3);
    // 並びがばらばらでも・前後が少しずれても。
    const std::vector<Vec3> mixed{{0.8f, 0, -1.3f}, {-0.8f, 0, 1.35f}, {0.8f, 0, 1.3f}, {-0.8f, 0, -1.3f}};
    const std::vector<Axle> b = AxlesOf(mixed);
    CHECK(b.size() == 2 && b[0].left == 1 && b[0].right == 2 && b[1].left == 3 && b[1].right == 0);
    // 真ん中のタイヤ (バイク) は片側だけの組。
    const std::vector<Vec3> bike{{0, 0, -0.7f}, {0, 0, 0.75f}};
    const std::vector<Axle> c = AxlesOf(bike);
    CHECK(c.size() == 2 && c[0].right == 1 && c[0].left == -1 && c[1].right == 0);
}

RM_TEST(Vehicles_CarSettlesDrivesAndTurnsRight) {
    Scene s = NewScene();
    const int car = CarOnFloor(s);
    Run(s, 120);  // 2 秒: 落ちて止まる
    Vehicle& v = Get<Vehicle>(s, car);
    CHECK(v.running);
    CHECK(VehicleWorldOf(s).Count() == 1);
    CHECK(v.wheelsOnGround == 4);
    const Vec3 rest = Get<space3d::Transform>(s, car).position;
    CHECK(rest.y > 0.3f && rest.y < 1.0f);  // タイヤで立っている (箱の底は床から浮く)
    CHECK(std::fabs(v.speed) < 0.2f);
    // アクセル: 前 (+Z) へ走る。
    v.forward = 1;
    Run(s, 180);
    CHECK(v.speed > 3);
    CHECK(v.rpm > v.minRpm);
    CHECK(v.gear >= 1);
    const Vec3 ahead = Get<space3d::Transform>(s, car).position;
    CHECK(ahead.z > rest.z + 3);
    CHECK(std::fabs(ahead.x - rest.x) < 0.5f);
    // ハンドル +: 右 (+X) へ曲がる。
    v.right = 1;
    Run(s, 120);
    const Vec3 turned = Get<space3d::Transform>(s, car).position;
    CHECK(turned.x > ahead.x + 1);
    // 逆に押す: 止まるまではブレーキ (バックに入らず遅くなる)。
    v.right = 0;
    const float fast = v.speed;
    v.forward = -1;
    Run(s, 30);
    CHECK(v.speed < fast);
    CHECK(v.speed > -0.5f);
}

RM_TEST(Vehicles_RebuiltBodyAndRemovedVehicleAreSafe) {
    Scene s = NewScene();
    const int car = CarOnFloor(s);
    Run(s, 30);
    CHECK(VehicleWorldOf(s).Count() == 1);
    // 物理が物体を作り直す (動き方を変える): 拘束は物体と一緒に外れ、次の刻みで付け直す。
    Get<physics::Rigidbody>(s, car).motion = physics::Motion::Kinematic;
    Run(s, 2);
    CHECK(!Get<Vehicle>(s, car).running);
    Get<physics::Rigidbody>(s, car).motion = physics::Motion::Dynamic;
    Run(s, 30);
    CHECK(Get<Vehicle>(s, car).running);
    CHECK(VehicleWorldOf(s).Count() == 1);
    // 値を変える (Play 中にインスペクターで): 作り直す。
    Get<Vehicle>(s, car).engineTorque = 800;
    Run(s, 5);
    CHECK(Get<Vehicle>(s, car).running);
    // 部品を消す・物を消す。
    s.RemoveComponent(car, reflect::TypeOf<Vehicle>().name);
    Run(s, 2);
    CHECK(VehicleWorldOf(s).Count() == 0);
    Add<Vehicle>(s, car);
    Run(s, 2);
    CHECK(VehicleWorldOf(s).Count() == 1);
    const int ids[] = {car};
    s.Delete(ids);
    Run(s, 2);
    CHECK(VehicleWorldOf(s).Count() == 0);
}

RM_TEST(Vehicles_WheelLookFollowsTheWheel) {
    Scene s = NewScene();
    const int car = CarOnFloor(s);
    const int look = s.Create("タイヤ", car);
    Add<space3d::Transform>(s, look).scale = {0.7f, 0.25f, 0.7f};
    Get<Vehicle>(s, car).wheels[0].look.id = static_cast<uint64_t>(look);
    Run(s, 120);
    const space3d::Transform& t = Get<space3d::Transform>(s, look);
    // 車から見た所: 1 つ目のタイヤ (-0.8, -0.25, 1.3) の近く (サスペンションで少し上)。
    CHECK(std::fabs(t.position.x + 0.8f) < 0.05f);
    CHECK(std::fabs(t.position.z - 1.3f) < 0.05f);
    CHECK(t.position.y > -0.3f && t.position.y < 0.1f);
    // 軸が Y の円柱が横 (X) を向く: Z まわりに 90 度。大きさはそのまま。
    const Vec3 axis = space3d::TransformPoint(space3d::RotationMatrix(t.rotation), {0, 1, 0});
    CHECK(std::fabs(std::fabs(axis.x) - 1) < 0.05f && std::fabs(axis.y) < 0.05f);
    CHECK(std::fabs(t.scale.x - 0.7f) < 1e-3f && std::fabs(t.scale.y - 0.25f) < 1e-3f);
}

RM_TEST(Vehicles_MissingBodyIsToldAndScriptTableWrites) {
    Scene s = NewScene();
    const int lone = s.Create("箱の無い車");
    Add<space3d::Transform>(s, lone);
    Add<Vehicle>(s, lone);
    Run(s, 2);
    CHECK(!Get<Vehicle>(s, lone).running);
    CHECK(VehicleWorldOf(s).Count() == 0);
    // スクリプトの表: 入力を書き、様子を読む。
    game_production::ScriptWorld w;
    w.scene = &s;
    const auto& part = ScriptVehiclePart();
    const auto* t = static_cast<const RmVehicleApi*>(part.table);
    CHECK(t->setInput(&w, static_cast<uint64_t>(lone), 2.0f, -0.5f, 0.25f, 1.0f) == 1);
    const Vehicle& v = Get<Vehicle>(s, lone);
    CHECK(v.forward == 1.0f && v.right == -0.5f && v.brake == 0.25f && v.handBrake == 1.0f);
    CHECK(t->setGear(&w, static_cast<uint64_t>(lone), 3) == 1 && v.wantGear == 3);
    RmVehicleState st{};
    CHECK(t->state(&w, static_cast<uint64_t>(lone), &st) == 1 && st.running == 0);
    CHECK(t->setInput(&w, 999999, 1, 0, 0, 0) == 0);  // 無い物
}
