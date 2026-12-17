// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 乗り物)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "VehicleDrive.h"

#include "RM3D.h"
#include "RMPhysics.h"
#include "RMVehicle.h"

#include <format>

namespace rm::vehicles {

void VehicleDrive::BeginPlay(rm::Entity self) {
    steer = 0;
    speed = 0;
    throttle = 0;
    toldNoVehicle = false;
    toldMoving = false;
    overTime = 0;
    rm::Log::Info(std::format("乗り物の操作: 「{}」を運転します", self.Name()));
}

void VehicleDrive::Tick(rm::Entity self, float dt) {
    Upright(self, dt);
    if (rm::Vehicle::GetState(self).kind == rm::Vehicle::Kind::Airplane) {
        Fly(self, dt);
        return;
    }
    float accel = 0, want = 0, brake = 0, hand = 0;
    if (Driving(self)) {
        if (!accelAction.empty()) accel = rm::Input::Axis(accelAction.c_str());
        if (!steerAction.empty()) want = rm::Input::Axis(steerAction.c_str());
        if (!brakeAction.empty()) brake = rm::Input::Down(brakeAction.c_str()) ? 1.0f : 0.0f;
        if (!handBrakeAction.empty()) hand = rm::Input::Down(handBrakeAction.c_str()) ? 1.0f : 0.0f;
    } else {
        brake = 1;
    }
    // ハンドルはなめらかに (キーの 0 / 1 でも急に切らない)。
    steer = steerTime > 0 ? rm::Math::MoveTowards(steer, want, dt / steerTime) : want;
    if (!rm::Vehicle::SetInput(self, accel, steer, brake, hand)) {
        if (!toldNoVehicle) rm::Log::Warn(std::format("乗り物の操作: 「{}」に部品「乗り物」がありません。付けると走ります", self.Name()));
        toldNoVehicle = true;
        speed = 0;
        return;
    }
    speed = rm::Vehicle::GetState(self).speed;
    if (!toldMoving && (speed > 1.0f || speed < -1.0f)) {
        rm::Log::Info(std::format("乗り物の操作: 「{}」が走り出しました", self.Name()));
        toldMoving = true;
    }
}

// 入力を読む: 「入力で動かす」がオンで、「乗っている時だけ」なら誰かが乗っている。
bool VehicleDrive::Driving(rm::Entity self) const {
    return enabled && (!onlyWithDriver || rm::Vehicle::GetState(self).driver.Valid());
}

// 飛行機: 推力は押している間に上げ下げ (離すとそのまま)。舵はアクションの値そのまま。
void VehicleDrive::Fly(rm::Entity self, float dt) {
    float push = 0, pitch = 0, roll = 0, yaw = 0;
    if (Driving(self)) {
        if (!throttleAction.empty()) push = rm::Input::Axis(throttleAction.c_str());
        if (!pitchAction.empty()) pitch = rm::Input::Axis(pitchAction.c_str()) * (invertPitch ? 1.0f : -1.0f);
        if (!rollAction.empty()) roll = rm::Input::Axis(rollAction.c_str());
        if (!yawAction.empty()) yaw = rm::Input::Axis(yawAction.c_str());
    } else {
        push = -1;
    }
    throttle = rm::Math::Clamp(throttle + push * dt / (throttleTime > 0 ? throttleTime : 0.01f), 0.0f, 1.0f);
    rm::Vehicle::SetFlight(self, throttle, pitch, roll, yaw);
    rm::Vehicle::SetInput(self, 0, 0, push < 0 ? -push : 0.0f);
    const rm::Vehicle::State st = rm::Vehicle::GetState(self);
    speed = st.speed;
    if (!toldMoving && st.running && st.wheelsOnGround == 0 && speed > 5.0f) {
        rm::Log::Info(std::format("乗り物の操作: 「{}」が飛び立ちました", self.Name()));
        toldMoving = true;
    }
}

// ひっくり返った (上が 70 度より傾いた) まま止まっている: uprightAfter 秒で、上から見た向きだけ残して起こし、1 m 持ち上げる
// (動きは止める)。タイヤか脚で落ちて立つ。自転車は人が乗っている時だけ (降りて倒れたのはそのまま: 部品の「支える」)。
void VehicleDrive::Upright(rm::Entity self, float dt) {
    const rm::Vehicle::State st = rm::Vehicle::GetState(self);
    rm::Transform3D at(self);
    const bool parked = st.kind == rm::Vehicle::Kind::Bicycle && !st.driver.Valid();
    const bool over = st.running && !parked && at.Up().y < 0.34f && st.speed > -1.0f && st.speed < 1.0f;
    overTime = (uprightAfter > 0 && over) ? overTime + dt : 0.0f;
    if (overTime < uprightAfter || uprightAfter <= 0) return;
    overTime = 0;
    const rm::Vec3 ahead = at.Forward();
    const float yaw = (ahead.x * ahead.x + ahead.z * ahead.z) > 1e-6f ? rm::Math::Atan2(ahead.x, ahead.z) * rm::Math::Rad2Deg : at.WorldRotation().y;
    at.SetWorldRotation({0, yaw, 0});
    at.SetWorldPosition(at.WorldPosition() + rm::Vec3{0, 1.0f, 0});
    rm::Physics::SetVelocity(self, {0, 0, 0});
    rm::Physics::SetAngularVelocity(self, {0, 0, 0});
    rm::Log::Info(std::format("乗り物の操作: 「{}」がひっくり返ったので起こしました", self.Name()));
}

}  // namespace rm::vehicles
