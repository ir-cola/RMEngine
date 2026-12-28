// プラグイン 乗り物 (plugins/rm_engine/vehicles) のテスト: 純粋な計算 (PedalsFor・AxlesOf) と、物理の世界の中の車
// (Jolt の VehicleConstraint): 床に着いて止まる・アクセルで前へ走る・ハンドルの + で右へ曲がる・逆に押すとブレーキ・
// 物理が物体を作り直しても落ちない・タイヤの見た目が動く・スクリプトの表。乗る・降りる (Ride.h)・エンジンの音 (つなぎ
// 乗り物 × 音)。

#include "Test.h"

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/vehicles/runtime/Ride.h"
#include "rm_engine/vehicles/runtime/ScriptVehicle.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"
#include "rm_engine/vehicles/runtime/VehicleMath.h"
#include "rm_engine/vehicles/runtime/VehicleWorld.h"
#include "rm_engine/vehicles/runtime/sdk/RMVehicleAbi.h"
#include "rm_engine/vehicles_x_audio/runtime/BicycleSound.h"
#include "rm_engine/vehicles_x_audio/runtime/EngineSound.h"
#include "rm_engine/vehicles_x_audio/runtime/Register.h"

#include <cmath>
#include <new>
#include <numbers>
#include <typeinfo>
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

// 床の上にバイク (240 kg・箱 0.4 x 0.6 x 0.8・タイヤ 2 つ)。タイヤが床に触れる高さに置く。バイクの id を返す。
int BikeOnFloor(Scene& s) {
    const int floor = s.Create("床");
    Add<space3d::Transform>(s, floor).position = {0, -0.5f, 0};
    Add<physics::Collider>(s, floor).size = {400, 1, 400};
    const int bike = s.Create("バイク");
    Add<space3d::Transform>(s, bike).position = {0, 0.8f, 0};
    Add<physics::Collider>(s, bike).size = {0.4f, 0.6f, 0.8f};
    Add<physics::Rigidbody>(s, bike).mass = 240;
    Add<Vehicle>(s, bike) = DefaultsOf(VehicleKind::Motorcycle);
    return bike;
}

// 床の上に飛行機 (1000 kg・胴の箱 1.2 x 1.2 x 6・着陸の脚 3 つ)。飛行機の id を返す。
int PlaneOnFloor(Scene& s, FlightMode mode) {
    const int floor = s.Create("床");
    Add<space3d::Transform>(s, floor).position = {0, -0.5f, 0};
    Add<physics::Collider>(s, floor).size = {2000, 1, 2000};
    const int plane = s.Create("飛行機");
    Add<space3d::Transform>(s, plane).position = {0, 1.3f, 0};
    Add<physics::Collider>(s, plane).size = {1.2f, 1.2f, 6.0f};
    Add<physics::Rigidbody>(s, plane).mass = 1000;
    Vehicle& v = Add<Vehicle>(s, plane) = DefaultsOf(VehicleKind::Airplane);
    v.flightMode = mode;
    return plane;
}

// 物の上の向き (ワールド)。
Vec3 UpOf(Scene& s, int id) {
    return space3d::TransformPoint(space3d::RotationMatrix(Get<space3d::Transform>(s, id).rotation), {0, 1, 0});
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

RM_TEST(Vehicles_SwitchingKindKeepsWhatYouChanged) {
    // 車 -> バイク: 初めのままの欄はバイクの値に、自分で変えた欄 (トルク) はそのまま。
    Vehicle before;
    before.engineTorque = 800;
    Vehicle after = before;
    after.kind = VehicleKind::Motorcycle;
    SwitchKind(before, after);
    const Vehicle bike = DefaultsOf(VehicleKind::Motorcycle);
    CHECK(after.kind == VehicleKind::Motorcycle);
    CHECK(after.wheels.size() == 2 && after.wheels[0].steer && !after.wheels[0].drive && after.wheels[1].drive);
    CHECK(after.engineTorque == 800);
    CHECK(after.maxRpm == bike.maxRpm && after.gearRatios == bike.gearRatios && after.antiRoll == 0);
    // バイク -> 車: タイヤを動かしていなければ 4 つに戻る。
    Vehicle back = after;
    back.kind = VehicleKind::Car;
    SwitchKind(after, back);
    CHECK(back.wheels.size() == 4 && back.engineTorque == 800 && back.maxRpm == Vehicle{}.maxRpm);
    // タイヤを自分で変えた: そのまま。
    Vehicle moved = after;
    moved.wheels[0].position.z = 0.9f;
    Vehicle car = moved;
    car.kind = VehicleKind::Car;
    SwitchKind(moved, car);
    CHECK(car.wheels.size() == 2 && car.wheels[0].position.z == 0.9f);
    // 種類が同じ: 何もしない。
    Vehicle same = before;
    same.maxRpm = 7000;
    SwitchKind(before, same);
    CHECK(same.maxRpm == 7000 && same.wheels.size() == 4);
}

RM_TEST(Vehicles_CasterTiltsTheFrontFork) {
    const Vehicle bike = DefaultsOf(VehicleKind::Motorcycle);
    const Vec3 front = SuspensionDirection(bike, bike.wheels[0]);
    CHECK(std::fabs(front.x) < 1e-6f && front.y < -0.8f && front.z > 0.4f);  // 30 度: 下の端が前
    CHECK(std::fabs(front.y * front.y + front.z * front.z - 1) < 1e-5f);
    const Vec3 rear = SuspensionDirection(bike, bike.wheels[1]);
    CHECK(rear.y == -1 && rear.z == 0);
    // 付け根は、伸びきった時の中心から向きの逆へ長さだけ。
    const Vec3 mount = MountOf(bike, bike.wheels[0]);
    CHECK(std::fabs(mount.y - (bike.wheels[0].position.y - front.y * bike.suspensionLength)) < 1e-5f);
    CHECK(mount.z < bike.wheels[0].position.z);
    // 車はハンドルのタイヤもまっすぐ下。
    const Vehicle car;
    const Vec3 down = SuspensionDirection(car, car.wheels[0]);
    CHECK(down.y == -1 && down.z == 0);
    CHECK(std::fabs(MountOf(car, car.wheels[0]).y - (car.wheels[0].position.y + car.suspensionLength)) < 1e-6f);
}

RM_TEST(Vehicles_MotorcycleStandsDrivesAndLeansIntoTheTurn) {
    Scene s = NewScene();
    const int bike = BikeOnFloor(s);
    Run(s, 120);  // 2 秒: 立ったまま止まる
    Vehicle& v = Get<Vehicle>(s, bike);
    CHECK(v.running);
    CHECK(v.wheelsOnGround == 2);
    CHECK(UpOf(s, bike).y > 0.95f);
    v.forward = 1;
    Run(s, 180);
    CHECK(v.speed > 3);
    CHECK(UpOf(s, bike).y > 0.9f);
    const Vec3 ahead = Get<space3d::Transform>(s, bike).position;
    // ハンドル +: 右 (+X) へ曲がり、右へ倒れる。
    v.right = 1;
    Run(s, 60);
    CHECK(UpOf(s, bike).x > 0.05f);
    Run(s, 60);
    CHECK(Get<space3d::Transform>(s, bike).position.x > ahead.x + 0.5f);
    CHECK(UpOf(s, bike).y > 0.5f);  // (倒れきっていない)
}

RM_TEST(Vehicles_FlightPushesLiftsAndTurns) {
    Vehicle v = DefaultsOf(VehicleKind::Airplane);
    FlightState st;
    st.mass = 1000;
    // 止まっている: 推力だけ。舵は効かない。
    v.throttle = 1;
    v.pitch = 1;
    FlightPush p = FlightOf(v, st);
    CHECK(std::fabs(p.force.z - v.thrust) < 1e-3f && std::fabs(p.force.y) < 1e-3f);
    CHECK(p.angularAccel.x == 0 && p.angularAccel.y == 0 && p.angularAccel.z == 0);
    // 遊びやすい: 浮く速さで重さを支えきる。機首を上げる = -X。
    st.velocity = {0, 0, v.liftSpeed};
    p = FlightOf(v, st);
    CHECK(std::fabs(p.force.y - st.mass * st.gravity) < 1.0f);
    CHECK(p.angularAccel.x < 0);
    v.pitch = 0;
    v.roll = 1;
    CHECK(FlightOf(v, st).angularAccel.z < 0);  // 右へ傾ける = -Z
    v.roll = 0;
    v.yaw = 1;
    CHECK(FlightOf(v, st).angularAccel.y > 0);  // 右を向く = +Y
    v.yaw = 0;
    // 着地している (脚が触れてから機首を上げるまで) 間は浮かせない: 揚力なし、速さを寄せる力は上へ向けない (脚で立つと機首が
    // 上を向き、前はそのまま勝手に浮いた・着陸で跳ねて浮き上がった)。機首を上げると今までどおり。
    {
        Vehicle g = v;
        g.pitch = 0;
        FlightState on = st;
        on.velocity = {0, -2, v.liftSpeed};  // (機首が上を向いている: 機体から見ると下へ動いている)
        on.landed = true;
        const float weight = on.mass * on.gravity;
        CHECK(FlightOf(g, on).force.y < 0.05f * weight);  // (空気の抵抗の縦の分だけ)
        on.landed = false;
        CHECK(FlightOf(g, on).force.y > weight);
        on.landed = true;
        g.pitch = 0.5f;
        CHECK(FlightOf(g, on).force.y > weight);
    }
    // 推力いっぱいで最高速度: 前後の力がつり合う。
    st.velocity = {0, 0, v.maxSpeed};
    CHECK(std::fabs(FlightOf(v, st).force.z) < 1.0f);
    // 右へ傾いて手を離す: 左へ戻す (+Z) と、右を向く (+Y)。
    st.velocity = {0, 0, v.liftSpeed};
    st.up = {-0.5f, 0.866f, 0};
    p = FlightOf(v, st);
    CHECK(p.angularAccel.z > 0 && p.angularAccel.y > 0);
    // 本物に近い: 迎え角で揚力が増え、失速すると減る。
    v.flightMode = FlightMode::Realistic;
    st.up = {0, 1, 0};
    v.throttle = 0;
    auto liftAt = [&](float deg) {
        const float a = deg * 3.14159265f / 180.f;
        st.velocity = {0, -40 * std::sin(a), 40 * std::cos(a)};
        const FlightPush f = FlightOf(v, st);
        return f.force.y;  // (機体は水平: 上向きの力)
    };
    CHECK(liftAt(10) > liftAt(0));
    CHECK(liftAt(40) < liftAt(14));
    // 迎え角があると機首を下げる向きに戻す (+X)。
    st.velocity = {0, -5, 40};
    CHECK(FlightOf(v, st).angularAccel.x > 0);
}

RM_TEST(Vehicles_AirplaneTakesOffClimbsAndBanksRight) {
    for (const FlightMode mode : {FlightMode::Arcade, FlightMode::Realistic}) {
        Scene s = NewScene();
        const int plane = PlaneOnFloor(s, mode);
        Run(s, 120);  // 2 秒: 脚で立って止まる (後ろの脚が重さを多く受けるので、少し機首が上がる)
        Vehicle& v = Get<Vehicle>(s, plane);
        CHECK(v.running);
        CHECK(v.wheelsOnGround == 3);
        const float ground = v.altitude;
        // 推力いっぱい。浮く速さを超えたら、機首が 10 度くらい上を向くまで上げる。
        v.throttle = 1;
        for (int i = 0; i < 600; ++i) {
            const Vec3 nose = space3d::TransformPoint(space3d::RotationMatrix(Get<space3d::Transform>(s, plane).rotation), {0, 0, 1});
            v.pitch = v.speed > 30 && nose.y < 0.17f ? 0.3f : 0.0f;
            Run(s, 1);
        }
        CHECK(v.wheelsOnGround == 0);
        CHECK(v.altitude > ground + 5);
        CHECK(UpOf(s, plane).y > 0.5f);
        // 右へ傾けて、離して機首を少し上げる: 右 (+X) へ曲がる。
        const float x = Get<space3d::Transform>(s, plane).position.x;
        v.pitch = 0;
        v.roll = 1;
        Run(s, 20);
        CHECK(UpOf(s, plane).x > 0.1f);
        v.roll = 0;
        v.pitch = 0.5f;
        Run(s, 120);
        CHECK(Get<space3d::Transform>(s, plane).position.x > x + 3);
    }
}

namespace {

// スクリプトの代わり: enabled の欄を持つ「スクリプト」の型 (乗っている間オフになる)。
struct FakeMove {
    bool enabled = true;
    int steps = 0;
};
const reflect::FieldDesc kFakeMoveFields[] = {
    {.name = "enabled", .value = {reflect::FieldType::Bool}, .access = [](void* o) -> void* { return &static_cast<FakeMove*>(o)->enabled; }},
    {.name = "steps", .value = {reflect::FieldType::Int}, .access = [](void* o) -> void* { return &static_cast<FakeMove*>(o)->steps; }},
};
const reflect::TypeDesc kFakeMove{"test::FakeMove", "動く (テスト)", reflect::TypeKind::Script, sizeof(FakeMove), kFakeMoveFields,
                                  [](void* p) { new (p) FakeMove(); }, [](void* p) { static_cast<FakeMove*>(p)->~FakeMove(); },
                                  [](void* d, const void* src) { *static_cast<FakeMove*>(d) = *static_cast<const FakeMove*>(src); },
                                  []() -> const std::type_info& { return typeid(FakeMove); }, "TestVehicles.cpp"};

Vec3 WorldOf(Scene& s, int id) { return space3d::TransformPoint(game_x_3d::WorldMatrixOf(s, id), {0, 0, 0}); }

void RunRidesOnce(Scene& s) {
    game_production::SystemContext ctx{s};
    RunRides(ctx);
}

}  // namespace

// 乗る: 乗り物の子になって座席に見え、体の部品 (キャラクター) を預かり、スクリプトの enabled をオフ。降りる: 降りる位置に
// 立ち (傾き無し)、キャラクターが同じ値で戻り、enabled も戻る。乗っている間も車は走り、乗った人は一緒に動く。
RM_TEST(Vehicles_BoardSeatsTheRiderAndLeaveGivesEverythingBack) {
    Scene s = NewScene();
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<physics::Rigidbody>(), &reflect::TypeOf<physics::Collider>(),
                         &reflect::TypeOf<physics::Character>(), &reflect::TypeOf<Vehicle>()});
    const int car = CarOnFloor(s);
    const int rider = s.Create("人");
    Add<space3d::Transform>(s, rider).position = {3, 0, 0};
    Add<physics::Character>(s, rider).radius = 0.4f;
    {
        game_production::Component c;
        c.type = kFakeMove.name;
        c.value = reflect::Object(kFakeMove);
        s.Find(rider)->components.push_back(std::move(c));
    }
    Run(s, 60);
    Vehicle& v = Get<Vehicle>(s, car);
    CHECK(v.running && v.wheelsOnGround == 4);
    CHECK(NearestFreeVehicle(s, WorldOf(s, rider), 2.0f) == 0);  // (3 m 離れている)
    CHECK(NearestFreeVehicle(s, WorldOf(s, rider), 3.5f) == car);
    CHECK(!Board(s, car, car) && !Board(s, 999, rider));

    CHECK(Board(s, car, rider));
    CHECK(s.Find(rider)->data.parent == car && v.driver == rider && VehicleOfRider(s, rider) == car);
    CHECK(Get<space3d::Transform>(s, rider).position == v.seat);
    CHECK(s.Find(rider)->FindComponent(reflect::TypeOf<physics::Character>().name) == nullptr);
    CHECK(!static_cast<FakeMove*>(s.Find(rider)->FindComponent(kFakeMove.name)->value.Get())->enabled);
    CHECK(NearestFreeVehicle(s, WorldOf(s, car), 3.5f) == 0);  // (もう乗っている)
    const int other = s.Create("ほかの人");
    Add<space3d::Transform>(s, other);
    CHECK(!Board(s, car, other));

    // 乗ったまま走る: 車は前へ、乗った人は一緒に。
    const float z0 = WorldOf(s, car).z;
    v.forward = 1;
    Run(s, 120);
    CHECK(v.running && WorldOf(s, car).z > z0 + 2);
    const Vec3 seatAt = space3d::TransformPoint(game_x_3d::WorldMatrixOf(s, car), v.seat);
    const Vec3 r = WorldOf(s, rider);
    CHECK(std::fabs(r.x - seatAt.x) + std::fabs(r.y - seatAt.y) + std::fabs(r.z - seatAt.z) < 1e-3f);
    v.forward = 0;
    v.brake = 1;
    Run(s, 60);

    const Vec3 exitAt = space3d::TransformPoint(game_x_3d::WorldMatrixOf(s, car), v.exitAt);
    CHECK(Leave(s, car) == rider);
    CHECK(Leave(s, car) == 0);
    CHECK(s.Find(rider)->data.parent == 0 && v.driver == 0 && VehicleOfRider(s, rider) == 0);
    const space3d::Transform& t = Get<space3d::Transform>(s, rider);
    CHECK(std::fabs(t.position.x - exitAt.x) + std::fabs(t.position.y - exitAt.y) + std::fabs(t.position.z - exitAt.z) < 1e-3f);
    CHECK(std::fabs(t.rotation.x) < 1e-3f && std::fabs(t.rotation.z) < 1e-3f);
    CHECK(Get<physics::Character>(s, rider).radius == 0.4f);
    CHECK(static_cast<FakeMove*>(s.Find(rider)->FindComponent(kFakeMove.name)->value.Get())->enabled);
    Run(s, 30);  // (キャラクターが物理に戻って立つ)
    CHECK(Get<space3d::Transform>(s, rider).position.y > -0.5f);

    // スクリプトは頼むだけ: システム「乗り降り」が次のフレームの初めに行う。
    v.wantDriver = rider;
    RunRidesOnce(s);
    CHECK(v.driver == rider && v.wantDriver == 0 && s.Find(rider)->data.parent == car);
    v.wantLeave = true;
    RunRidesOnce(s);
    CHECK(v.driver == 0 && !v.wantLeave && s.Find(rider)->data.parent == 0);
    // 乗った人が消えた: 乗り物は空になる。
    CHECK(Board(s, car, rider));
    const int gone[] = {rider};
    s.Delete(gone);
    RunRidesOnce(s);
    CHECK(v.driver == 0 && VehicleOfRider(s, rider) == 0);
    CHECK(Board(s, car, other));
}

// エンジンの音: 回転数 (飛行機は推力) でアイドリングから一番高いまで。動いていない乗り物はアイドリング。乗っていない時に
// 鳴らさない。システムは同じ物の音源に書く。
RM_TEST(Vehicles_EngineSoundFollowsTheRevs) {
    using vehicles_x_audio::EngineSound;
    using vehicles_x_audio::EngineVoiceOf;
    const EngineSound sound;
    Vehicle v;
    v.rpm = v.maxRpm;
    CHECK(EngineVoiceOf(v, sound).pitch == sound.idlePitch);  // (running でない)
    v.running = true;
    CHECK(std::fabs(EngineVoiceOf(v, sound).pitch - sound.topPitch) < 1e-4f && std::fabs(EngineVoiceOf(v, sound).volume - sound.topVolume) < 1e-4f);
    v.rpm = (v.minRpm + v.maxRpm) / 2;
    CHECK(std::fabs(EngineVoiceOf(v, sound).pitch - (sound.idlePitch + sound.topPitch) / 2) < 1e-4f);
    v.rpm = 0;
    CHECK(EngineVoiceOf(v, sound).pitch == sound.idlePitch);
    Vehicle plane = DefaultsOf(VehicleKind::Airplane);
    plane.running = true;
    plane.throttle = 1;
    CHECK(std::fabs(EngineVoiceOf(plane, sound).pitch - sound.topPitch) < 1e-4f);
    EngineSound quiet;
    quiet.silentWhenEmpty = true;
    CHECK(EngineVoiceOf(v, quiet).volume == 0);
    v.driver = 5;
    CHECK(EngineVoiceOf(v, quiet).volume == quiet.idleVolume);

    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<Vehicle>(), &reflect::TypeOf<EngineSound>(), &reflect::TypeOf<game_x_audio::AudioSource>()});
    const int car = s.Create("車");
    Vehicle& cv = Add<Vehicle>(s, car);
    Add<EngineSound>(s, car);
    game_x_audio::AudioSource& src = Add<game_x_audio::AudioSource>(s, car);
    cv.running = true;
    cv.rpm = cv.maxRpm;
    game_production::SystemContext ctx{s};
    vehicles_x_audio::RunEngineSounds(ctx);
    CHECK(std::fabs(src.pitch - sound.topPitch) < 1e-4f && std::fabs(src.volume - sound.topVolume) < 1e-4f);
    const int bare = s.Create("音源の無い車");
    Add<Vehicle>(s, bare);
    Add<EngineSound>(s, bare);
    vehicles_x_audio::RunEngineSounds(ctx);  // (言うだけ。落ちない)
    CHECK(Get<EngineSound>(s, bare).toldNoSource);
}

// 自転車 (2026-12-17。NEXT_DESIGN 18 章): こぐ力 (ほぼ一定のパワー・上限・下がる・空気の抵抗)・支えるか・こぐ速さ・種類の初めの値。
RM_TEST(Vehicles_BicyclePedalForceSupportAndCadence) {
    const Vehicle b = DefaultsOf(VehicleKind::Bicycle);
    CHECK(b.kind == VehicleKind::Bicycle && b.wheels.size() == 2 && b.wheels[0].steer && !b.wheels[0].drive && b.wheels[1].drive);
    CHECK(b.support == BicycleSupport::FootDown && b.pedalPower > 0 && b.maxSpeed < 20);
    // 遅い時は上限の力・速いほどパワー ÷ 速さ・平らな所の最高速度で釣り合う (空気の抵抗と同じ)。
    CHECK(std::fabs(PedalForceOf(b, 1, 0, true) - b.pedalForce) < 1e-3f);
    const float at4 = PedalForceOf(b, 1, 4, true);
    const float drag4 = -PedalForceOf(b, 0, 4, true);
    CHECK(std::fabs(at4 + drag4 - b.pedalPower / 4) < 1e-3f && drag4 > 0);
    CHECK(std::fabs(PedalForceOf(b, 1, b.maxSpeed, true)) < 1e-3f);
    CHECK(PedalForceOf(b, 1, b.maxSpeed + 1, true) < 0);
    CHECK(PedalForceOf(b, 0.5f, 6, true) < PedalForceOf(b, 1, 6, true));
    // こぐタイヤが浮いている: 空気の抵抗だけ。
    CHECK(std::fabs(PedalForceOf(b, 1, 4, false) + drag4) < 1e-3f);
    // 足で下がる: 止まっていれば後ろへ上限の力、下がる速さで 0 (と小さな空気)。0: 下がらない。
    CHECK(std::fabs(PedalForceOf(b, -1, 0, true) + b.pedalForce) < 1e-3f);
    CHECK(std::fabs(PedalForceOf(b, -1, -b.backSpeed, true)) < 2);  // (空気の抵抗だけ)
    Vehicle noBack = b;
    noBack.backSpeed = 0;
    CHECK(PedalForceOf(noBack, -1, 0, true) == 0);
    // 支えるか: 補助輪はいつも / 足をつくは乗っているか速い時 (まだ誰も乗っていない時も) / 本物は速いかこいでいる時。
    using R = BicycleRide;
    CHECK(BicycleHolds(BicycleSupport::TrainingWheels, R{.wasRidden = true}));
    CHECK(BicycleHolds(BicycleSupport::FootDown, R{.ridden = true, .wasRidden = true}) && !BicycleHolds(BicycleSupport::FootDown, R{.wasRidden = true}));
    CHECK(BicycleHolds(BicycleSupport::FootDown, R{.wasRidden = true, .speed = 3}));
    CHECK(BicycleHolds(BicycleSupport::FootDown, R{}));  // (まだ誰も乗っていない: スタンドで立つ)
    CHECK(!BicycleHolds(BicycleSupport::Real, R{.ridden = true, .wasRidden = true, .speed = 0.5f}) && !BicycleHolds(BicycleSupport::Real, R{}));
    CHECK(BicycleHolds(BicycleSupport::Real, R{.ridden = true, .wasRidden = true, .pedaling = true}));  // (こぎ出し)
    CHECK(BicycleHolds(BicycleSupport::Real, R{.wasRidden = true, .speed = -2}));
    // こぐ速さ: タイヤ 1 回転 (2π rad/s) = 60 rpm ÷ 比。こいでいないと 0。
    CHECK(std::fabs(CadenceOf(2 * std::numbers::pi_v<float>, true) - 60 / kChainRatio) < 1e-3f);
    CHECK(CadenceOf(10, false) == 0 && CadenceOf(-10, true) > 0);
    // 種類を自転車にすると、キャスター角・倒れる角度・最高速度も自転車の値。
    Vehicle car;
    Vehicle bike = car;
    bike.kind = VehicleKind::Bicycle;
    SwitchKind(car, bike);
    CHECK(bike.wheels.size() == 2 && bike.caster == b.caster && bike.maxLean == b.maxLean && bike.maxSpeed == b.maxSpeed);
    // サスペンションはバイクと同じくキャスター角だけ前へ傾く。
    CHECK(SuspensionDirection(b, b.wheels[0]).z > 0.2f && SuspensionDirection(b, b.wheels[1]).z == 0);
}

// 自転車の音: 止まると 0・速いほどタイヤは大きく、2 つとも高く。チェーンはこぐ時は小さく、空回りは大きく。
RM_TEST(Vehicles_BicycleSoundFollowsSpeedAndPedaling) {
    using vehicles_x_audio::BicycleSound;
    using vehicles_x_audio::BicycleVoiceOf;
    const BicycleSound s;
    Vehicle v = DefaultsOf(VehicleKind::Bicycle);
    v.speed = 5;
    CHECK(BicycleVoiceOf(v, s).chain.volume == 0 && BicycleVoiceOf(v, s).tire.volume == 0);  // (running でない)
    v.running = true;
    v.speed = 0;
    CHECK(BicycleVoiceOf(v, s).chain.volume == 0 && BicycleVoiceOf(v, s).tire.volume == 0 && BicycleVoiceOf(v, s).tire.pitch == s.slowPitch);
    v.speed = v.maxSpeed;
    CHECK(std::fabs(BicycleVoiceOf(v, s).tire.volume - s.tireVolume) < 1e-4f && std::fabs(BicycleVoiceOf(v, s).tire.pitch - s.topPitch) < 1e-4f);
    CHECK(std::fabs(BicycleVoiceOf(v, s).chain.volume - s.coastVolume) < 1e-4f);  // (こいでいない: 空回り)
    v.rpm = 80;
    CHECK(std::fabs(BicycleVoiceOf(v, s).chain.volume - s.pedalVolume) < 1e-4f);
    v.speed = v.maxSpeed / 2;
    CHECK(std::fabs(BicycleVoiceOf(v, s).tire.pitch - (s.slowPitch + s.topPitch) / 2) < 1e-4f);
    v.speed = -1.5f;  // (下がる時も鳴る)
    CHECK(BicycleVoiceOf(v, s).tire.volume > 0);
}

// 当たる相手を選ぶ (physics の CollisionLayers.h): 車体もタイヤも、車のレイヤーと当たらない道には乗らない。Play 中に変えられる。
RM_TEST(Vehicles_WheelsFollowTheCollisionLayer) {
    Scene s = NewScene();
    const int car = CarOnFloor(s);
    physics::CollisionLayers layers;
    physics::SetLayersApart(layers, "Ghost", "", true);
    physics::WorldOf(s).SetLayers({"Ghost"}, layers);
    Run(s, 120);
    const float rest = Get<space3d::Transform>(s, car).position.y;
    CHECK(rest > 0.2f);
    s.Find(car)->data.layer = "Ghost";
    Run(s, 60);
    CHECK(Get<space3d::Transform>(s, car).position.y < rest - 2.f);
}
