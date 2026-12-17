// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 流れる背景: 下へ流れ、下の端を越えたら上へ戻る (星・雲・地面の模様)。縦の STG の「進んでいる」感じを出す。
#pragma once

#include "RM.h"

namespace rm::stg {

RM_SCRIPT(Label="流れる背景")
struct StgScroll {
    RM_PROPERTY(Edit, Label="速さ (m/s)", Tooltip="下へ流れる速さ (- で上へ)", Min=-1000, Max=1000) float speed = 1.5f;
    RM_PROPERTY(Edit, Label="繰り返す高さ (m)", Tooltip="位置 Y が -高さ/2 より下へ行くと、高さの分だけ上へ戻します", Min=0.1, Max=100000) float loopHeight = 12;

    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::stg
