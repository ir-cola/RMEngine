// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 横アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 横アクションの拾う物: コイン (得点。100 枚で残機 +1) と 1UP (残機 +1)。拾うのは「横アクションのゲーム」(タグ ActPickup)。
// 少しふわふわ浮く。
#pragma once

#include "RM.h"

namespace rm::action {

RM_ENUM(Label="拾う物の種類")
enum class ActPickupKind {
    RM_ITEM(Label="コイン") Coin,
    RM_ITEM(Label="1UP") Life,  // 残機が 1 つ増える
};

RM_SCRIPT(Label="横アクションの拾う物")
struct ActPickup {
    RM_PROPERTY(Edit, Label="種類") ActPickupKind kind = ActPickupKind::Coin;
    RM_PROPERTY(Edit, Label="得点", Min=0, Max=1000000) int score = 100;
    RM_PROPERTY(Edit, Label="拾う半径 (m)", Min=0, Max=100) float radius = 0.4f;
    RM_PROPERTY(Edit, Label="ふわふわの幅 (m)", Min=0, Max=10) float bob = 0.08f;

    RM_TRANSIENT() rm::Vec2 home;
    RM_TRANSIENT() float time = 0;

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::action
