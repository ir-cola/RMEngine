// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 3D アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "A3Fx.h"

#include "RM3D.h"

namespace rm::action3d {

void A3Fx::BeginPlay(rm::Entity self) {
    time = 0;
    baseScale = rm::Transform3D(self).Scale();
}

void A3Fx::Tick(rm::Entity self, float dt) {
    time += dt;
    const rm::Transform3D t(self);
    t.SetScale(baseScale * (1.0f + grow * time));
    t.SetWorldPosition(t.WorldPosition() + rm::Vec3{0, rise * dt, 0});
    if (time >= life) self.Destroy();
}

}  // namespace rm::action3d
