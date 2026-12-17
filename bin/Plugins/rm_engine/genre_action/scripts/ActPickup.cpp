// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 横アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "ActPickup.h"

#include "RM2D.h"
#include "RMAction.h"

namespace rm::action {

void ActPickup::BeginPlay(rm::Entity self) {
    self.SetTag("ActPickup");
    home = rm::Transform2D(self).WorldPosition();
    time = home.x * 0.37f;  // 並んだコインが少しずつずれて浮く
}

void ActPickup::Tick(rm::Entity self, float dt) {
    time += dt;
    rm::Transform2D(self).SetWorldPosition(home + rm::Vec2{0, Bob(time, 1.2f, bob)});
}

}  // namespace rm::action
