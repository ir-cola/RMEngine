// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 横アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "ActCheckpoint.h"

namespace rm::action {

void ActCheckpoint::BeginPlay(rm::Entity self) {
    self.SetTag("ActCheckpoint");
    reached = false;
}

void ActCheckpoint::Reach(rm::Entity self) {
    if (reached) return;
    reached = true;
    if (flag.id != 0) rm::Object::SetColor(rm::Entity(flag), reachedColor);
    (void)self;
}

}  // namespace rm::action
