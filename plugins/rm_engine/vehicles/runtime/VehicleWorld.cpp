#include "rm_engine/vehicles/runtime/VehicleWorld.h"

#include "base/Log.h"
#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/physics/runtime/JoltAccess.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"
#include "rm_engine/vehicles/runtime/VehicleMath.h"

// Jolt のヘッダーは /W4 で警告を 0 に保つ対象ではない。
#pragma warning(push, 0)
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/MotionProperties.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Vehicle/MotorcycleController.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>
#pragma warning(pop)

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rm::vehicles {

namespace {

using game_production::Component;
using game_production::Scene;
using game_production::SceneEntity;
using physics::JoltAccess;

constexpr float kDeg = std::numbers::pi_v<float> / 180.f;

JPH::Vec3 J(Vec3 v) { return JPH::Vec3(v.x, v.y, v.z); }

// Jolt の行列 (列が軸) を Transform の行列 (m[列][行]) に。
space3d::Mat4 FromJolt(const JPH::Mat44& m) {
    space3d::Mat4 out;
    for (int c = 0; c < 4; ++c) {
        const JPH::Vec4 col = m.GetColumn4(static_cast<JPH::uint>(c));
        out.m[c][0] = col.GetX();
        out.m[c][1] = col.GetY();
        out.m[c][2] = col.GetZ();
        out.m[c][3] = col.GetW();
    }
    return out;
}

// 前向き (乗り物の +Z) の速さ (m/s)。
float ForwardSpeed(const JPH::BodyInterface& bi, JPH::BodyID body) {
    return (bi.GetRotation(body).Conjugated() * bi.GetLinearVelocity(body)).GetZ();
}

// エンジンでタイヤを回す種類 (車・バイク)。飛行機のタイヤは着陸の脚、自転車は人がこぐ (Pedal)。
bool HasEngine(const Vehicle& v) { return v.kind == VehicleKind::Car || v.kind == VehicleKind::Motorcycle; }

// 2 輪 (丸いタイヤ・自分で倒れないようにする) の種類。
bool OnTwoWheels(VehicleKind kind) { return kind == VehicleKind::Motorcycle || kind == VehicleKind::Bicycle; }

// タイヤの滑りにくさの曲線に `grip` を掛ける (形は Jolt の既定のまま)。
void ScaleFriction(JPH::LinearCurve& curve, float grip) {
    for (JPH::LinearCurve::Point& p : curve.mPoints) p.mY *= grip;
}

}  // namespace

struct VehicleWorld::Impl {
    struct Rec {
        JPH::Ref<JPH::VehicleConstraint> c;
        JPH::BodyID body;
        Vehicle made;                         // 作った時の値 (違うと: 作り直す)
        JPH::RefConst<JPH::Shape> wrapped;    // 重心を下げて包んだ形 (物体の形がこれでない: 物理が形を変えた -> 包み直す)
        float wrappedDrop = 0;
        bool seen = false;
        bool toldMade = false;
        bool toldGround = false;  // 全部のタイヤが地面に着いたと知らせた (1 度)
        bool ridden = false;      // 自転車: この Play で人が乗った (足をつく: それまではスタンドで立てておく)
        bool landed = false;      // 飛行機: 着地している (タイヤが触れてから、機首を上げるまで。FlightState::landed)
    };
    std::unordered_map<int, Rec> recs;
    std::unordered_set<int> told;  // 作れない理由を知らせた物 (1 つにつき 1 度)

    void TellOnce(int entity, const std::string& text) {
        if (told.insert(entity).second) log::Warn("乗り物: {}", text);
    }

    static void Drop(physics::PhysicsWorld& pw, Rec& r) {
        if (r.c) JoltAccess::Detach(pw, r.c.GetPtr());
        r.c = nullptr;
    }

    // 物体の形を、重心を `drop` だけ下げた形で包む (物理が形を変えた時も包み直す)。質量はそのまま、慣性は新しい形から。
    static void WrapShape(JPH::PhysicsSystem& system, Rec& r, float drop) {
        JPH::BodyInterface& bi = system.GetBodyInterface();
        const JPH::RefConst<JPH::Shape> now = bi.GetShape(r.body);
        if (now.GetPtr() == r.wrapped.GetPtr() && drop == r.wrappedDrop) return;
        // 包んだ物のまま値だけ変わった: 中の形を包み直す。物理が置いた新しい形: それを包む。
        const JPH::Shape* inner = now.GetPtr();
        if (now.GetPtr() == r.wrapped.GetPtr() && now->GetSubType() == JPH::EShapeSubType::OffsetCenterOfMass) {
            inner = static_cast<const JPH::OffsetCenterOfMassShape*>(now.GetPtr())->GetInnerShape();
        }
        const JPH::RefConst<JPH::Shape> shape = drop != 0 ? JPH::RefConst<JPH::Shape>(new JPH::OffsetCenterOfMassShape(inner, JPH::Vec3(0, -drop, 0)))
                                                          : JPH::RefConst<JPH::Shape>(inner);
        if (shape.GetPtr() != now.GetPtr()) {
            bi.SetShape(r.body, shape, false, JPH::EActivation::Activate);
            JPH::BodyLockWrite lock(system.GetBodyLockInterface(), r.body);
            if (lock.Succeeded() && lock.GetBody().IsDynamic()) {
                JPH::MotionProperties& motion = *lock.GetBody().GetMotionProperties();
                JPH::MassProperties mass = shape->GetMassProperties();
                mass.ScaleToMass(1.0f / std::max(motion.GetInverseMass(), 1e-6f));
                motion.SetMassProperties(motion.GetAllowedDOFs(), mass);
            }
        }
        r.wrapped = shape;
        r.wrappedDrop = drop;
    }

    // 飛行機: 推力・揚力・抗力・舵 (FlightOf) を、次の物理の刻みに加える (Jolt は刻みの後に足した力を消す)。
    static void Fly(JPH::PhysicsSystem& system, JPH::BodyID body, const Vehicle& v, bool landed) {
        JPH::Vec3 force, torque;
        {
            JPH::BodyLockRead lock(system.GetBodyLockInterface(), body);
            if (!lock.Succeeded() || !lock.GetBody().IsDynamic()) return;
            const JPH::Body& b = lock.GetBody();
            const JPH::MotionProperties& m = *b.GetMotionProperties();
            const JPH::Quat rot = b.GetRotation();
            const JPH::Quat inv = rot.Conjugated();
            FlightState s;
            const JPH::Vec3 vel = inv * b.GetLinearVelocity(), ang = inv * b.GetAngularVelocity(), up = inv * JPH::Vec3::sAxisY();
            s.velocity = {vel.GetX(), vel.GetY(), vel.GetZ()};
            s.angularVelocity = {ang.GetX(), ang.GetY(), ang.GetZ()};
            s.up = {up.GetX(), up.GetY(), up.GetZ()};
            s.mass = 1.0f / std::max(m.GetInverseMass(), 1e-6f);
            s.gravity = system.GetGravity().Length() * m.GetGravityFactor();
            s.landed = landed;
            const FlightPush push = FlightOf(v, s);
            force = rot * J(push.force);
            // 角加速度 -> 回す力: 世界の向きの慣性 (逆の慣性の逆) を掛ける。
            JPH::Mat44 inertia;
            if (!inertia.SetInversed3x3(m.GetInverseInertiaForRotation(JPH::Mat44::sRotation(rot)))) inertia = JPH::Mat44::sZero();
            torque = inertia.Multiply3x3(rot * J(push.angularAccel));
        }
        JPH::BodyInterface& bi = system.GetBodyInterface();
        bi.AddForce(body, force);
        bi.AddTorque(body, torque);
    }

    // 自転車: こぐ力と空気の抵抗 (PedalForceOf) を次の物理の刻みに加え、止まったときに支えるか (BicycleHolds) を決める。
    // 支えない時は、まっすぐ立ったまま釣り合わないように、傾いている側 (まっすぐなら左: スタンドの側) へ少し押す
    // (重心が 5 cm ずれた重さの回す力)。
    // (Jolt の倒すばねは、刻みの中の速さの反復ごとに力積を足し直す: 減衰 × 刻み ÷ 前後の軸の回りにくさ が 1 を超えると反復が
    // 行き過ぎて回り出す。既定の強さ 5000・減衰 1000 は見本のバイク (240 kg・回りにくさ 約 32) 向けで、80 kg の自転車 (約 9)
    // では 2 を超える。回りにくさに比べてバイクと同じ強さにする = 0.02 秒の刻みで 0.6)
    static constexpr float kLeanSpringPerInertia = 156.0f, kLeanDampingPerInertia = 31.0f;

    static void Pedal(JPH::PhysicsSystem& system, Rec& r, const Vehicle& v, float pedal, float speed) {
        bool driven = false, touching = false;
        const JPH::Array<JPH::Wheel*>& wheels = r.c->GetWheels();
        for (size_t i = 0; i < wheels.size(); ++i) {
            touching = touching || wheels[i]->HasContact();
            driven = driven || (i < v.wheels.size() && v.wheels[i].drive && wheels[i]->HasContact());
        }
        r.ridden = r.ridden || v.driver != 0;
        const bool hold = BicycleHolds(v.support, {.ridden = v.driver != 0, .wasRidden = r.ridden, .pedaling = pedal > 0, .speed = speed});
        float mass = 0, roll = 0;
        {
            JPH::BodyLockWrite lock(system.GetBodyLockInterface(), r.body);
            if (!lock.Succeeded() || !lock.GetBody().IsDynamic()) return;
            JPH::MotionProperties& m = *lock.GetBody().GetMotionProperties();
            m.SetLinearDamping(0);  // (空気の抵抗は PedalForceOf が持つ。Jolt の既定 0.05 は 80 kg・5 m/s で 20 N の抵抗になる)
            mass = 1.0f / std::max(m.GetInverseMass(), 1e-6f);
            const JPH::Vec3 z = JPH::Vec3::sAxisZ();
            roll = 1.0f / std::max(z.Dot(m.GetInverseInertiaForRotation(JPH::Mat44::sIdentity()).Multiply3x3(z)), 1e-6f);
        }
        auto& moto = static_cast<JPH::MotorcycleController&>(*r.c->GetController());
        moto.EnableLeanController(hold);
        moto.SetLeanSpringConstant(kLeanSpringPerInertia * roll);
        moto.SetLeanSpringDamping(kLeanDampingPerInertia * roll);
        JPH::BodyInterface& bi = system.GetBodyInterface();
        const JPH::Quat rot = bi.GetRotation(r.body);
        const JPH::Vec3 ahead = rot * JPH::Vec3::sAxisZ();
        const float push = PedalForceOf(v, pedal, speed, driven);
        if (std::fabs(push) > 1e-3f) bi.AddForce(r.body, ahead * push);  // (0 の時は足さない: 足すと物体が目を覚まし、止まった自転車が眠れない)
        const float side = (rot * JPH::Vec3::sAxisX()).GetY();  // (+: 右が上 = 左へ傾いている)
        if (hold || !touching || std::fabs(side) > 0.05f) return;
        // (Jolt: 前の軸まわりの + は右を上げる = 左へ倒す)
        const float toward = side < -1e-4f ? -1.0f : 1.0f;
        bi.AddTorque(r.body, ahead * (toward * mass * system.GetGravity().Length() * 0.05f));
    }

    // 部品の値から Jolt の乗り物を作り、物理に付ける。false: 作れない (知らせた)。
    bool Make(physics::PhysicsWorld& pw, Rec& r, const Vehicle& v, int entity, const std::string& name) {
        JPH::PhysicsSystem& system = JoltAccess::System(pw);
        JPH::VehicleConstraintSettings vs;
        vs.mUp = JPH::Vec3::sAxisY();
        vs.mForward = JPH::Vec3::sAxisZ();
        vs.mMaxPitchRollAngle = std::clamp(v.maxTilt, 1.0f, 180.0f) * kDeg;
        const float length = std::max(v.suspensionLength, 0.01f);
        std::vector<Vec3> centers;
        for (const VehicleWheel& w : v.wheels) {
            JPH::Ref<JPH::WheelSettingsWV> s = new JPH::WheelSettingsWV;
            s->mPosition = J(MountOf(v, w));  // (付け根: 伸びきった時の中心から、伸びる向きの逆へ)
            s->mSuspensionDirection = J(SuspensionDirection(v, w));
            s->mSteeringAxis = -s->mSuspensionDirection;  // (バイクの前: フォークの向きに回る)
            s->mWheelUp = JPH::Vec3::sAxisY();
            s->mWheelForward = JPH::Vec3::sAxisZ();
            s->mSuspensionMaxLength = length;
            s->mSuspensionMinLength = std::clamp(length - std::max(v.suspensionTravel, 0.0f), 0.0f, length);
            s->mSuspensionSpring.mFrequency = std::max(v.suspensionFrequency, 0.1f);
            s->mSuspensionSpring.mDamping = std::clamp(v.suspensionDamping, 0.0f, 1.0f);
            s->mRadius = std::max(w.radius, 0.01f);
            s->mWidth = std::max(w.width, 0.01f);
            // (半径 0.3 m・20 kg のタイヤが 0.9: Jolt の既定。自転車は 1.2 kg ほどの輪: 重いままだと回りの減衰が 20 N ほどの
            // 抵抗になり、こいでも速くならない)
            const float heavy = v.kind == VehicleKind::Bicycle ? 0.13f : 0.9f;
            s->mInertia = heavy * (s->mRadius / 0.3f) * (s->mRadius / 0.3f);
            s->mMaxSteerAngle = w.steer ? std::clamp(v.maxSteerAngle, 0.0f, 89.0f) * kDeg : 0.0f;
            s->mMaxBrakeTorque = std::max(v.brakeTorque, 0.0f);
            s->mMaxHandBrakeTorque = w.handBrake ? std::max(v.handBrakeTorque, 0.0f) : 0.0f;
            ScaleFriction(s->mLongitudinalFriction, std::max(v.tireGrip, 0.0f));
            ScaleFriction(s->mLateralFriction, std::max(v.tireGrip, 0.0f));
            vs.mWheels.push_back(s.GetPtr());
            centers.push_back(w.position);
        }
        const bool bike = OnTwoWheels(v.kind);
        JPH::Ref<JPH::WheeledVehicleControllerSettings> cs;
        if (bike) {
            // バイクと自転車: 曲がるときに内へ倒す (倒す角度は速さとハンドルから。止まっていても立てておくばね。自転車は
            // 支えない時にばねを切る: Pedal)。
            JPH::Ref<JPH::MotorcycleControllerSettings> ms = new JPH::MotorcycleControllerSettings;
            ms->mMaxLeanAngle = std::clamp(v.maxLean, 0.0f, 80.0f) * kDeg;
            cs = ms.GetPtr();
        } else {
            cs = new JPH::WheeledVehicleControllerSettings;
        }
        cs->mEngine.mMaxTorque = std::max(v.engineTorque, 0.0f);
        cs->mEngine.mMinRPM = std::max(v.minRpm, 0.0f);
        cs->mEngine.mMaxRPM = std::max(v.maxRpm, cs->mEngine.mMinRPM + 1);
        cs->mTransmission.mMode = v.gearMode == GearMode::Manual ? JPH::ETransmissionMode::Manual : JPH::ETransmissionMode::Auto;
        cs->mTransmission.mGearRatios.clear();
        for (const float g : v.gearRatios) {
            if (g > 0) cs->mTransmission.mGearRatios.push_back(g);
        }
        if (cs->mTransmission.mGearRatios.empty()) cs->mTransmission.mGearRatios.push_back(1.0f);
        cs->mTransmission.mReverseGearRatios = {-std::max(v.reverseRatio, 0.01f)};
        cs->mTransmission.mShiftUpRPM = v.shiftUpRpm;
        cs->mTransmission.mShiftDownRPM = std::min(v.shiftDownRpm, v.shiftUpRpm);
        // 左右の組ごとにデフ (エンジンで回るタイヤだけ) と横転しにくさ (両側がある組)。
        const std::vector<Axle> axles = AxlesOf(centers);
        for (const Axle& a : axles) {
            const bool engine = HasEngine(v);
            const int l = engine && a.left >= 0 && v.wheels[static_cast<size_t>(a.left)].drive ? a.left : -1;
            const int rr = engine && a.right >= 0 && v.wheels[static_cast<size_t>(a.right)].drive ? a.right : -1;
            if (l >= 0 || rr >= 0) {
                JPH::VehicleDifferentialSettings d;
                d.mLeftWheel = l;
                d.mRightWheel = rr;
                d.mDifferentialRatio = std::max(v.differentialRatio, 0.01f);
                cs->mDifferentials.push_back(d);
            }
            if (a.left >= 0 && a.right >= 0 && v.antiRoll > 0) {
                JPH::VehicleAntiRollBar bar;
                bar.mLeftWheel = a.left;
                bar.mRightWheel = a.right;
                bar.mStiffness = v.antiRoll;
                vs.mAntiRollBars.push_back(bar);
            }
        }
        for (JPH::VehicleDifferentialSettings& d : cs->mDifferentials) d.mEngineTorqueRatio = 1.0f / static_cast<float>(cs->mDifferentials.size());
        if (cs->mDifferentials.empty() && HasEngine(v)) TellOnce(entity, std::format("「{}」: 「エンジンで回る」タイヤがありません (走りません)", name));
        if (v.kind == VehicleKind::Bicycle && std::none_of(v.wheels.begin(), v.wheels.end(), [](const VehicleWheel& w) { return w.drive; })) {
            TellOnce(entity, std::format("「{}」: 「エンジンで回る」タイヤ (自転車: こいで回るタイヤ) がありません (こいでも進みません)", name));
        }
        vs.mController = cs;
        {
            JPH::BodyLockWrite lock(system.GetBodyLockInterface(), r.body);
            if (!lock.Succeeded()) return false;
            r.c = new JPH::VehicleConstraint(lock.GetBody(), vs);
        }
        JoltAccess::Attach(pw, entity, JPH::Ref<JPH::Constraint>(r.c.GetPtr()), r.c.GetPtr());
        r.made = v;
        const char* kind = v.kind == VehicleKind::Motorcycle ? "バイク" : v.kind == VehicleKind::Bicycle ? "自転車" : v.kind == VehicleKind::Airplane ? "飛行機" : "車";
        if (!r.toldMade) log::Info("乗り物: 「{}」を作りました ({}・タイヤ {} 個)", name, kind, v.wheels.size());
        r.toldMade = true;
        return true;
    }

    void Before(Scene& scene) {
        physics::PhysicsWorld& pw = physics::WorldOf(scene);
        JPH::PhysicsSystem& system = JoltAccess::System(pw);
        JPH::BodyInterface& bi = system.GetBodyInterface();
        for (auto& [e, r] : recs) r.seen = false;
        game_production::ForEachComponent(scene, reflect::TypeOf<Vehicle>().name, [&](SceneEntity& e, Component& c) {
            if (!c.Known()) return;
            Vehicle& v = *static_cast<Vehicle*>(c.value.Get());
            const int id = e.data.id;
            if (recs.contains(id) && recs[id].seen) return;  // (1 つの物に 2 つ目の部品: 使わない)
            v.running = false;
            const JPH::BodyID body = JoltAccess::DynamicBody(pw, scene, id);
            if (body.IsInvalid()) {
                TellOnce(id, std::format("「{}」に剛体 (動き方「動く」) と 3D のコライダーが要ります", e.data.name));
                return;
            }
            if (v.wheels.empty()) {
                TellOnce(id, std::format("「{}」にタイヤがありません", e.data.name));
                return;
            }
            Rec& r = recs[id];
            r.seen = true;
            const bool changed = !r.c || !JoltAccess::Attached(pw, r.c.GetPtr()) || r.body != body ||
                                 !reflect::Equals(reflect::TypeOf<Vehicle>(), &r.made, &v);
            if (changed) {
                Drop(pw, r);
                if (r.body != body) r.wrapped = nullptr;
                r.body = body;
            }
            WrapShape(system, r, v.centerOfMassDrop);
            if (changed && !Make(pw, r, v, id, e.data.name)) return;
            // タイヤが地面を調べる円柱 (バイクは丸いタイヤ: 角の丸みを幅の半分いっぱいに = 倒れても当たり方が変わらない)。車体の
            // レイヤーと当たる物にだけ乗る: Play 中に「レイヤー」が変わったら作り直す。
            const JPH::ObjectLayer layer = JoltAccess::MovingLayer(pw, scene, id);
            if (const auto* t = r.c->GetVehicleCollisionTester(); !t || t->GetObjectLayer() != layer) {
                r.c->SetVehicleCollisionTester(new JPH::VehicleCollisionTesterCastCylinder(layer, OnTwoWheels(v.kind) ? 1.0f : 0.05f));
            }
            v.running = true;
            auto& ctl = static_cast<JPH::WheeledVehicleController&>(*r.c->GetController());
            if (v.kind == VehicleKind::Airplane) {
                // 着地: (前の刻みで) タイヤが地面に触れてから、機首を上げるまで。跳ねて浮いた間も続く。
                bool touching = false;
                for (const JPH::Wheel* w : r.c->GetWheels()) touching = touching || w->HasContact();
                if (v.pitch > 0) r.landed = false;
                else if (touching) r.landed = true;
                Fly(system, body, v, r.landed);
                // 地上: 前のタイヤのハンドルは向きを変える舵と一緒に、ブレーキはそのまま (エンジンは使わない)。
                ctl.SetDriverInput(0, -std::clamp(v.yaw, -1.0f, 1.0f), std::clamp(v.brake, 0.0f, 1.0f), std::clamp(v.handBrake, 0.0f, 1.0f));
                if (v.throttle > 0 || v.pitch != 0 || v.roll != 0 || v.yaw != 0 || v.brake != 0) bi.ActivateBody(body);
                return;
            }
            // 運転の入力。
            const float speed = ForwardSpeed(bi, body);
            if (v.kind == VehicleKind::Bicycle) {
                // 自転車: エンジンは使わない (タイヤは空回り)。こぐ力は物体に直に。ブレーキとハンドルは車と同じ。
                const Pedals p = PedalsFor(v.forward, v.brake, speed, v.lastForward);
                ctl.SetDriverInput(0, -std::clamp(v.right, -1.0f, 1.0f), p.brake, std::clamp(v.handBrake, 0.0f, 1.0f));
                Pedal(system, r, v, p.forward, speed);
                if (p.forward != 0 || v.right != 0 || p.brake != 0 || v.handBrake != 0) bi.ActivateBody(body);
                return;
            }
            const bool manual = v.gearMode == GearMode::Manual;
            Pedals p = PedalsFor(v.forward, v.brake, speed, v.lastForward);
            if (manual) {
                p.forward = std::max(p.forward, 0.0f);
                const int top = static_cast<int>(ctl.GetTransmission().mGearRatios.size());
                ctl.GetTransmission().Set(std::clamp(v.wantGear, -1, top), 1.0f);
            }
            // (Jolt はハンドルの + を左に回す: この世界は左手系で、+X が右)
            ctl.SetDriverInput(p.forward, -std::clamp(v.right, -1.0f, 1.0f), p.brake, std::clamp(v.handBrake, 0.0f, 1.0f));
            if (p.forward != 0 || v.right != 0 || p.brake != 0 || v.handBrake != 0) bi.ActivateBody(body);
        });
        // 無くなった部品 (物・部品・有効が無くなった): 外す。
        for (auto it = recs.begin(); it != recs.end();) {
            if (!it->second.seen) {
                Drop(pw, it->second);
                it = recs.erase(it);
            } else {
                ++it;
            }
        }
    }

    void After(Scene& scene) {
        physics::PhysicsWorld* pw = physics::FindWorldOf(scene);
        if (!pw) return;
        JPH::PhysicsSystem& system = JoltAccess::System(*pw);
        const JPH::BodyInterface& bi = system.GetBodyInterface();
        const std::string transformType = reflect::TypeOf<space3d::Transform>().name;
        game_production::ForEachComponent(scene, reflect::TypeOf<Vehicle>().name, [&](SceneEntity& e, Component& c) {
            if (!c.Known()) return;
            Vehicle& v = *static_cast<Vehicle*>(c.value.Get());
            const auto it = recs.find(e.data.id);
            if (it == recs.end() || !it->second.c || !JoltAccess::Attached(*pw, it->second.c.GetPtr())) return;
            Rec& r = it->second;
            const auto& ctl = static_cast<const JPH::WheeledVehicleController&>(*r.c->GetController());
            v.rpm = ctl.GetEngine().GetCurrentRPM();
            v.gear = ctl.GetTransmission().GetCurrentGear();
            if (v.kind == VehicleKind::Bicycle) {
                // こぐ速さ: こいで回るタイヤ (初めの 1 つ) の回りから。ギアは 1 つ。
                float spin = 0;
                for (size_t i = 0; i < v.wheels.size() && i < r.c->GetWheels().size(); ++i) {
                    if (v.wheels[i].drive) {
                        spin = r.c->GetWheel(static_cast<JPH::uint>(i))->GetAngularVelocity();
                        break;
                    }
                }
                v.rpm = CadenceOf(spin, v.forward > 0 && ForwardSpeed(bi, r.body) > -0.1f);
                v.gear = 1;
            }
            v.speed = ForwardSpeed(bi, r.body);
            v.altitude = static_cast<float>(bi.GetCenterOfMassPosition(r.body).GetY());
            v.wheelsOnGround = 0;
            for (const JPH::Wheel* w : r.c->GetWheels()) v.wheelsOnGround += w->HasContact() ? 1 : 0;
            if (!r.toldGround && v.wheelsOnGround > 0 && v.wheelsOnGround == static_cast<int>(r.c->GetWheels().size())) {
                log::Info("乗り物: 「{}」のタイヤ {} 個が地面に着きました", e.data.name, v.wheelsOnGround);
                r.toldGround = true;
            }
            // タイヤの見た目: 物体の所から Jolt のタイヤの所 (軸が Y の円柱を回す行列) へ。大きさはその物のまま。
            const JPH::RMat44 body = bi.GetWorldTransform(r.body);
            for (size_t i = 0; i < v.wheels.size() && i < r.c->GetWheels().size(); ++i) {
                const int look = static_cast<int>(v.wheels[i].look.id);
                SceneEntity* le = look > 0 && look != e.data.id ? scene.Find(look) : nullptr;
                Component* tc = le ? le->FindComponent(transformType) : nullptr;
                if (!tc || !tc->Known()) continue;
                auto& t = *static_cast<space3d::Transform*>(tc->value.Get());
                const space3d::Mat4 world = FromJolt(body * r.c->GetWheelLocalTransform(static_cast<JPH::uint>(i), JPH::Vec3::sAxisY(), JPH::Vec3::sAxisX()));
                const space3d::Mat4 parent = game_x_3d::WorldMatrixOf(scene, look, false);
                space3d::WorldPlacement want = space3d::Decompose(world, t.rotation);
                want.scale = space3d::Decompose(game_x_3d::WorldMatrixOf(scene, look)).scale;
                t = space3d::FromWorld(t, parent, want);
            }
        });
    }
};

VehicleWorld::VehicleWorld() : impl_(std::make_unique<Impl>()) {}
VehicleWorld::~VehicleWorld() = default;

void VehicleWorld::BeforeStep(Scene& scene, float) { impl_->Before(scene); }
void VehicleWorld::AfterStep(Scene& scene) { impl_->After(scene); }

size_t VehicleWorld::Count() const {
    size_t n = 0;
    for (const auto& [e, r] : impl_->recs) n += r.c ? 1 : 0;
    return n;
}

VehicleWorld& VehicleWorldOf(Scene& scene) { return scene.PlayState<VehicleWorld>("rm_engine.vehicles.world"); }
VehicleWorld* FindVehicleWorldOf(Scene& scene) { return static_cast<VehicleWorld*>(scene.PlayStatesOf().Slot("rm_engine.vehicles.world").get()); }

void RunVehiclesBefore(game_production::SystemContext& ctx) { VehicleWorldOf(ctx.scene).BeforeStep(ctx.scene, ctx.dt); }
void RunVehiclesAfter(game_production::SystemContext& ctx) {
    if (VehicleWorld* w = FindVehicleWorldOf(ctx.scene)) w->AfterStep(ctx.scene);
}

}  // namespace rm::vehicles
