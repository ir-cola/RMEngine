// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "StgBullet.h"

#include "StgCommon.h"

namespace rm::stg {

void StgBullet::BeginPlay(rm::Entity self) {
    time = 0;
    self.SetTag(fromPlayer ? "StgShot" : "StgBullet");
}

void StgBullet::Tick(rm::Entity self, float dt) {
    time += dt;
    if (turn != 0) velocity = Turn(velocity, turn * dt);
    rm::Transform2D body(self);
    const rm::Vec2 p = body.WorldPosition() + velocity * dt;
    body.SetWorldPosition(p);
    if (faceVelocity && (velocity.x != 0 || velocity.y != 0)) body.SetWorldRotation(AimDegrees({0, 0}, velocity));
    rm::Vec2 min{-100, -100}, max{100, 100};
    CameraBox(min, max);
    if (time >= life || Outside(p, min, max, 1.0f)) self.Destroy();
}

}  // namespace rm::stg
