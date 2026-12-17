// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "StgItem.h"

#include "StgCommon.h"

#include <algorithm>

namespace rm::stg {

void StgItem::BeginPlay(rm::Entity self) {
    vy = popSpeed;
    self.SetTag("StgItem");
}

void StgItem::Tick(rm::Entity self, float dt) {
    vy = std::max(vy - gravity * dt, -fallSpeed);
    rm::Transform2D body(self);
    const rm::Vec2 p = body.WorldPosition() + rm::Vec2{0, vy * dt};
    body.SetWorldPosition(p);
    rm::Vec2 min{-100, -100}, max{100, 100};
    CameraBox(min, max);
    if (p.y < min.y - 1.0f) self.Destroy();
}

}  // namespace rm::stg
