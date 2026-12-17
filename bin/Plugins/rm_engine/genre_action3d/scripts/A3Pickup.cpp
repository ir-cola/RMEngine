// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 3D アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "A3Pickup.h"

#include "A3Game.h"
#include "RM3D.h"
#include "RMAction3D.h"

#include <cmath>

namespace rm::action3d {

void A3Pickup::BeginPlay(rm::Entity self) {
    time = 0;
    home = rm::Transform3D(self).WorldPosition();
}

void A3Pickup::Tick(rm::Entity self, float dt) {
    time += dt;
    const rm::Transform3D t(self);
    t.SetWorldPosition(home + rm::Vec3{0, std::sin(time * 3.0f) * bob, 0});
    t.SetRotation(rm::Vec3{0, time * spin, 0});
    const rm::Entity player = rm::FindWithTag("Player");
    if (!player.Valid() || !player.Active()) return;
    const rm::Vec3 p = rm::Transform3D(player).WorldPosition() + rm::Vec3{0, 0.8f, 0};
    const rm::Vec3 d = p - t.WorldPosition();
    if (d.x * d.x + d.y * d.y + d.z * d.z > radius * radius) return;
    A3Game* g = A3Game::Find();
    if (!g || !g->HealPlayer(heal)) return;
    if (!sparkle.Empty()) {
        if (const rm::Entity fx = rm::Spawn(sparkle); fx.Valid()) rm::Transform3D(fx).SetWorldPosition(t.WorldPosition());
    }
    self.Destroy();
}

}  // namespace rm::action3d
