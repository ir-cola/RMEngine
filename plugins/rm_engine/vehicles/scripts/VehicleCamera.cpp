// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 乗り物)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "VehicleCamera.h"

#include "RM3D.h"
#include "RMVehicle.h"

#include <cmath>

namespace rm::vehicles {

void VehicleCamera::BeginPlay(rm::Entity) {
    following = 0;
}

void VehicleCamera::Tick(rm::Entity self, float dt) {
    rm::Entity car(target);
    if (!car.Valid()) car = self.Parent();
    if (!car.Valid()) return;
    const rm::Transform3D at(car);
    const bool plane = rm::Vehicle::GetState(car).kind == rm::Vehicle::Kind::Airplane;
    // 追う向き: 飛行機は機体のまま、車とバイクは水平に (真上や真下を向いた時は前の向きのまま)。
    rm::Vec3 wantBack = -at.Forward(), wantUp{0, 1, 0};
    if (plane) {
        wantUp = at.Up();
    } else {
        wantBack.y = 0;
        if (rm::Length(wantBack) < 0.1f) wantBack = back;
        wantBack = rm::Normalize(wantBack);
    }
    const float k = (car.id != following || smoothing <= 0) ? 1.0f : 1.0f - std::exp(-dt / smoothing);
    following = car.id;
    back = rm::Normalize(rm::Lerp(back, wantBack, k));
    up = rm::Normalize(rm::Lerp(up, wantUp, k));
    const rm::Vec3 center = at.WorldPosition();
    rm::Transform3D me(self);
    me.SetWorldPosition(center + back * distance + up * height);
    me.LookAt(center + up * lookHeight, up);
}

}  // namespace rm::vehicles
