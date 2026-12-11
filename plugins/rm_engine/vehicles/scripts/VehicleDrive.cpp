// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 乗り物)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "VehicleDrive.h"

#include "RMVehicle.h"

#include <format>

namespace rm::vehicles {

void VehicleDrive::BeginPlay(rm::Entity self) {
    steer = 0;
    speed = 0;
    toldNoVehicle = false;
    toldMoving = false;
    rm::Log::Info(std::format("乗り物の操作: 「{}」を運転します", self.Name()));
}

void VehicleDrive::Tick(rm::Entity self, float dt) {
    float accel = 0, want = 0, brake = 0, hand = 0;
    if (enabled) {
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

}  // namespace rm::vehicles
