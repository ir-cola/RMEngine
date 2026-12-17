// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 横アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 横アクションの中間地点 (旗)。自分が触れると旗の色が変わり、やられた後はここから (一番右の中間地点)。触れるのを見るのは
// 「横アクションのゲーム」(タグ ActCheckpoint)。
#pragma once

#include "RM.h"

namespace rm::action {

RM_SCRIPT(Label="横アクションの中間地点")
struct ActCheckpoint {
    RM_PROPERTY(Edit, Label="旗", Tooltip="触れたら色を変える物 (スプライト)") rm::EntityRef flag;
    RM_PROPERTY(Edit, Label="触れた後の色") rm::Color reachedColor{0.3f, 0.9f, 0.4f, 1};
    RM_PROPERTY(Edit, Label="触れる幅 (半分, m)") rm::Vec2 half{0.5f, 1.5f};
    RM_PROPERTY(Edit, Label="出てくる所のずれ (m)", Tooltip="中間地点の位置から") rm::Vec2 spawnOffset{0, 0.1f};

    RM_TRANSIENT() bool reached = false;

    void BeginPlay(rm::Entity self);
    // 触れた (旗の色を変える)。もう触れていれば何もしない。
    void Reach(rm::Entity self);
};

}  // namespace rm::action
