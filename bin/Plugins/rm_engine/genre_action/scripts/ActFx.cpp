// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 横アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "ActFx.h"

#include "RM2D.h"

#include <algorithm>

namespace rm::action {

void ActFx::BeginPlay(rm::Entity self) {
    time = 0;
    baseScale = rm::Transform2D(self).Scale();
}

void ActFx::Tick(rm::Entity self, float dt) {
    time += dt;
    if (time >= life) {
        self.Destroy();
        return;
    }
    const float u = std::clamp(time / life, 0.0f, 1.0f);
    rm::Transform2D t(self);
    t.SetWorldPosition(t.WorldPosition() + rm::Vec2{0, rise * dt});
    if (squash) t.SetScale({baseScale.x, baseScale.y * (1 - u * 0.8f)});
    rm::Object::SetAlpha(self, 1 - u);
}

}  // namespace rm::action
