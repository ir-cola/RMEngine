// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: RPG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "RpgPlayer.h"

#include "RM2D.h"
#include "RMPhysics.h"

#include <cmath>

namespace rm::rpg {

void RpgPlayer::BeginPlay(rm::Entity self) {
    self.SetTag("Player");
    frozen = false;
    walked = 0;
    last = rm::Transform2D(self).WorldPosition();
}

void RpgPlayer::Tick(rm::Entity self, float dt) {
    (void)dt;
    rm::Vec2 in{0, 0};
    if (!frozen) {
        in.x = moveXAction.empty() ? 0.0f : rm::Input::Axis(moveXAction.c_str());
        in.y = moveYAction.empty() ? 0.0f : rm::Input::Axis(moveYAction.c_str());
    }
    const float len = std::sqrt(in.x * in.x + in.y * in.y);
    if (len > 1) in = {in.x / len, in.y / len};
    if (len > 0.2f) facing = len > 0 ? rm::Vec2{in.x / len, in.y / len} : facing;
    rm::Physics::SetVelocity(self, {in.x * speed, in.y * speed, 0});
    // 歩いた距離 (物理が動かした分。壁に当たって止まると増えない)。
    const rm::Vec2 now = rm::Transform2D(self).WorldPosition();
    const float dx = now.x - last.x, dy = now.y - last.y;
    const float d = std::sqrt(dx * dx + dy * dy);
    if (d < 2) walked += d;  // (瞬間移動は数えない)
    last = now;
}

}  // namespace rm::rpg
