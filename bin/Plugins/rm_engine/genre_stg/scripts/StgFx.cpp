// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "StgFx.h"

#include "RM2D.h"

namespace rm::stg {

void StgFx::BeginPlay(rm::Entity self) {
    time = 0;
    baseScale = rm::Transform2D(self).Scale();
    baseAlpha = rm::Object::GetColor(self).a;
}

void StgFx::Tick(rm::Entity self, float dt) {
    time += dt;
    const float t = time / life;
    if (grow > 0) rm::Transform2D(self).SetScale(baseScale * (1.0f + grow * time));
    if (fade) rm::Object::SetAlpha(self, baseAlpha * (1.0f - (t < 1 ? t : 1)));
    if (time >= life) self.Destroy();
}

}  // namespace rm::stg
