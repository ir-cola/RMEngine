// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 3D アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 3D アクションの回復: 遊ぶ人 (タグ Player) が近づくと体力を回復して消える。くるくる回って上下に揺れる。
// 体力がいっぱいのときは拾わない (残る)。
#pragma once

#include "RM.h"

namespace rm::action3d {

RM_SCRIPT(Label="3D アクションの回復")
struct A3Pickup {
    RM_PROPERTY(Edit, Label="回復する数", Min=1, Max=1000) int heal = 1;
    RM_PROPERTY(Edit, Label="拾う半径 (m)", Min=0, Max=100) float radius = 1.1f;
    RM_PROPERTY(Edit, Label="回る速さ (度/秒)", Min=-10000, Max=10000) float spin = 120;
    RM_PROPERTY(Edit, Label="揺れる幅 (m)", Min=0, Max=10) float bob = 0.15f;
    RM_PROPERTY(Edit, Label="拾った飾り", Tooltip="拾った所に出す Prefab") rm::PrefabRef sparkle;

    RM_TRANSIENT() float time = 0;
    RM_TRANSIENT() rm::Vec3 home{0, 0, 0};

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::action3d
