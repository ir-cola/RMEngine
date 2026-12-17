// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 3D アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 3D アクションの飾り: 倒れた敵の煙や拾った光など、少しの間だけ見せて消える物。大きくなりながら上へ動く。
#pragma once

#include "RM.h"

namespace rm::action3d {

RM_SCRIPT(Label="3D アクションの飾り (消える)")
struct A3Fx {
    RM_PROPERTY(Edit, Label="消えるまで (秒)", Min=0.01, Max=600) float life = 0.6f;
    RM_PROPERTY(Edit, Label="大きくなる (倍/秒)", Tooltip="大きさに 1 秒でこれだけ足す割合。0: そのまま", Min=0, Max=100) float grow = 2;
    RM_PROPERTY(Edit, Label="上へ動く速さ (m/s)", Min=-100, Max=100) float rise = 1;

    RM_TRANSIENT() float time = 0;
    RM_TRANSIENT() rm::Vec3 baseScale{1, 1, 1};

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::action3d
