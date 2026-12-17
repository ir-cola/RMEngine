// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// STG の飾り: 爆発やボムの光など、少しの間だけ見せて消える物。大きくなりながら薄くなる (色を持つ部品があれば)。
#pragma once

#include "RM.h"

namespace rm::stg {

RM_SCRIPT(Label="STG の飾り (消える)")
struct StgFx {
    RM_PROPERTY(Edit, Label="消えるまで (秒)", Min=0.01, Max=600) float life = 1;
    RM_PROPERTY(Edit, Label="大きくなる (倍/秒)", Tooltip="Transform 2D の大きさに 1 秒でこれだけ足す割合。0: そのまま", Min=0, Max=100) float grow = 0;
    RM_PROPERTY(Edit, Label="薄くなる", Tooltip="色の透明度を 1 から 0 へ (スプライトなど色を持つ部品)") bool fade = true;

    RM_TRANSIENT() float time = 0;
    RM_TRANSIENT() rm::Vec2 baseScale{1, 1};
    RM_TRANSIENT() float baseAlpha = 1;

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::stg
