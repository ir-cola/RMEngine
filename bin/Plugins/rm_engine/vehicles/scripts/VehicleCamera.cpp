// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 乗り物)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "VehicleCamera.h"

#include "RM3D.h"
#include "RMPhysics.h"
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
    const rm::Vec3 look = center + up * lookHeight;
    rm::Vec3 place = center + back * distance + up * height;
    // 壁に埋まらない: 見る点からカメラの所へ球を投げ (乗り物自身は除く)、当たったらその手前に。
    const rm::Vec3 toCamera = place - look;
    const float reach = rm::Length(toCamera);
    if (avoidWalls && reach > 0.01f) {
        constexpr float kRadius = 0.2f;
        rm::Physics::RayHit hit;
        if (rm::Physics::SphereCast(look, toCamera * (1.0f / reach), kRadius, reach, car, &hit)) place = look + toCamera * (hit.distance / reach);
    }
    rm::Transform3D me(self);
    me.SetWorldPosition(place);
    me.LookAt(look, up);
}

}  // namespace rm::vehicles
