// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 横アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 横アクションの消える飾り: 倒した敵・拾ったコインの所に出し、上へ動きながら薄くなって消える。
#pragma once

#include "RM.h"

namespace rm::action {

RM_SCRIPT(Label="横アクションの消える飾り")
struct ActFx {
    RM_PROPERTY(Edit, Label="消えるまで (秒)", Min=0.01, Max=60) float life = 0.5f;
    RM_PROPERTY(Edit, Label="上へ動く速さ (m/s)", Min=-100, Max=100) float rise = 1.5f;
    RM_PROPERTY(Edit, Label="つぶれる", Tooltip="縦につぶれていく (踏んだ敵)") bool squash = false;

    RM_TRANSIENT() float time = 0;
    RM_TRANSIENT() rm::Vec2 baseScale{1, 1};

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::action
