// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 横アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 横アクションのゴール (旗の竿)。自分が触れるとクリア。触れるのを見るのは「横アクションのゲーム」(タグ ActGoal)。
#pragma once

#include "RM.h"

namespace rm::action {

RM_SCRIPT(Label="横アクションのゴール")
struct ActGoal {
    RM_PROPERTY(Edit, Label="触れる幅 (半分, m)") rm::Vec2 half{0.4f, 3};
    RM_PROPERTY(Edit, Label="当たりの真ん中のずれ (m)", Tooltip="位置からの") rm::Vec2 offset{0, 3};

    void BeginPlay(rm::Entity self) { self.SetTag("ActGoal"); }
};

}  // namespace rm::action
