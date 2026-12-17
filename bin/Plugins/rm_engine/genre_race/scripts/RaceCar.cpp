// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: レース)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "RaceCar.h"

#include "RM3D.h"
#include "RMMath.h"
#include "RMVehicle.h"

namespace rm::race {

void RaceCar::AutoDrive(rm::Entity self, float dt, float topSpeed) {
    const rm::Transform3D t(self);
    const rm::Vec3 at = t.WorldPosition();
    const float speed = rm::Vehicle::GetState(self).speed;
    // 壁に引っかかって止まったら、少しの間ハンドルを逆に切ってバックする。
    if (backing > 0) {
        backing -= dt;
        rm::Vehicle::SetInput(self, -1.0f, -steerNow, 0);
        return;
    }
    stuck = std::fabs(speed) < 1.0f ? stuck + dt : 0.0f;
    const rm::Vec3 target = CpuTarget(points, progress.next, at, lookahead, lane);
    const float angle = SteerDegrees(at, t.Forward(), target);
    const Drive d = CpuDrive(angle, speed, topSpeed, 30.0f, 35.0f, cornerSpeed < topSpeed ? cornerSpeed : topSpeed);
    steerNow = d.steer;
    if (stuck > 2.0f) {
        stuck = 0;
        backing = 1.2f;
    }
    rm::Vehicle::SetInput(self, d.accel, d.steer, d.brake);
}

void RaceCar::Tick(rm::Entity self, float dt) {
    if (mode == 0) {
        rm::Vehicle::SetInput(self, 0, 0, 1.0f);
        return;
    }
    if (mode == 2) {
        AutoDrive(self, dt, cornerSpeed);
        return;
    }
    if (cpu) {
        AutoDrive(self, dt, maxSpeed);
        return;
    }
    const float accel = rm::Input::Axis(accelAction.c_str());
    const float want = rm::Math::Clamp(rm::Input::Axis(steerAction.c_str()), -1.0f, 1.0f);
    const float step = steerTime > 0 ? dt / steerTime : 2.0f;
    steerNow += rm::Math::Clamp(want - steerNow, -step, step);
    const float hand = !handBrakeAction.empty() && rm::Input::Down(handBrakeAction.c_str()) ? 1.0f : 0.0f;
    rm::Vehicle::SetInput(self, accel, steerNow, 0, hand);
}

}  // namespace rm::race
