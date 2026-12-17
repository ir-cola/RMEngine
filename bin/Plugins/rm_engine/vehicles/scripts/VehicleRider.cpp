// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 乗り物)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "VehicleRider.h"

#include "RM3D.h"
#include "RMVehicle.h"
#include "VehicleCamera.h"

#include <format>

namespace rm::vehicles {

void VehicleRider::BeginPlay(rm::Entity) {
    riding = 0;
    cameraBefore = 0;
}

void VehicleRider::Tick(rm::Entity self, float) {
    // 乗った・降りた (ほかのスクリプトの Board / Leave でも): カメラを替える。
    const rm::Entity in = rm::Vehicle::RidingIn(self);
    if (in.id != riding) {
        const rm::Entity cam(camera);
        if (in.Valid() && riding == 0) {
            if (cam.Valid()) {
                if (auto* follow = cam.Get<VehicleCamera>()) follow->target.id = in.id;
                cameraBefore = rm::Game::Camera().id;
                rm::Game::SetCamera(cam);
            }
        } else if (!in.Valid()) {
            if (cameraBefore != 0 && rm::Game::Camera() == cam) rm::Game::SetCamera(rm::Entity(cameraBefore));
            cameraBefore = 0;
        }
        riding = in.id;
    }
    if (action.empty() || !rm::Input::Pressed(action.c_str())) return;
    if (in.Valid()) {
        rm::Vehicle::Leave(in);
        return;
    }
    const rm::Entity near = rm::Vehicle::NearestFree(rm::Transform3D(self).WorldPosition(), reach);
    if (near.Valid()) rm::Vehicle::Board(near, self);
}

}  // namespace rm::vehicles
