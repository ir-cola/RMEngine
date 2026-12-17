// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 横アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "ActEnemy.h"

#include "RM2D.h"
#include "RMAction.h"

#include <cmath>

namespace rm::action {

void ActEnemy::BeginPlay(rm::Entity self) {
    self.SetTag("ActEnemy");
    home = rm::Transform2D(self).WorldPosition();
    x = home.x;
    dir = -1;
    time = 0;
}

void ActEnemy::Tick(rm::Entity self, float dt) {
    time += dt;
    rm::Vec2 p = home;
    if (move != ActMove::None) x = Patrol(x, dir, home.x - left, home.x + right, speed, dt);
    p.x = x;
    if (move == ActMove::Hop) p.y += Hop(time, hopTime, hopHeight);
    if (move == ActMove::Fly) p.y += Bob(time, bobTime, bobHeight);
    rm::Transform2D t(self);
    t.SetWorldPosition(p);
    if (faceMove && move != ActMove::None) {
        rm::Vec2 s = t.Scale();
        const float want = dir > 0 ? -std::abs(s.x) : std::abs(s.x);  // 絵は左向き
        if (s.x != want) {
            s.x = want;
            t.SetScale(s);
        }
    }
}

rm::Vec2 ActEnemy::Center(rm::Entity self) const { return rm::Transform2D(self).WorldPosition() + offset; }

}  // namespace rm::action
