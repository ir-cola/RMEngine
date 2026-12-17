// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "StgScroll.h"

#include "RM2D.h"

namespace rm::stg {

void StgScroll::Tick(rm::Entity self, float dt) {
    rm::Transform2D body(self);
    rm::Vec2 p = body.Position();
    p.y -= speed * dt;
    const float half = loopHeight * 0.5f;
    if (p.y < -half) p.y += loopHeight;
    if (p.y > half) p.y -= loopHeight;
    body.SetPosition(p);
}

}  // namespace rm::stg
