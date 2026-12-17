// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// STG のボス: 上から入ってきて左右に揺れ、体力 (同じ物の「STG の敵」) が減るごとに撃ち方を変える (3 段: 狙う扇と
// 大きな輪 → 渦 → 輪と速い扇)。体力のバー (UI のバー) を動かす。倒れると「STG のゲーム」が面をクリアにする。
#pragma once

#include "RM.h"

namespace rm::stg {

RM_SCRIPT(Label="STG のボス")
struct StgBoss {
    RM_PROPERTY(Edit, Label="止まる所", Tooltip="入ってきて止まる位置 (ここを中心に左右へ揺れる)") rm::Vec2 home{0, 2.8f};
    RM_PROPERTY(Edit, Label="入る速さ (m/s)", Min=0.01, Max=100) float enterSpeed = 2.5f;
    RM_PROPERTY(Edit, Label="揺れの幅 (m)", Min=0, Max=100) float swayWidth = 2.2f;
    RM_PROPERTY(Edit, Label="揺れの速さ (往復/秒)", Min=0, Max=10) float swaySpeed = 0.12f;
    RM_PROPERTY(Edit, Label="弾", Tooltip="小さい弾の Prefab") rm::PrefabRef bullet;
    RM_PROPERTY(Edit, Label="大きい弾", Tooltip="大きい弾の Prefab。空: 小さい弾") rm::PrefabRef bigBullet;
    RM_PROPERTY(Edit, Label="弾の速さ (m/s)", Min=0, Max=100) float bulletSpeed = 2.6f;
    RM_PROPERTY(Edit, Label="体力のバー", Tooltip="UI のバー (値 0〜1)。空: 出さない") rm::EntityRef hpBar;

    RM_TRANSIENT() float time = 0;
    RM_TRANSIENT() bool entered = false;  // 止まる所まで来た
    RM_TRANSIENT() int phase = -1;        // 今の段 (0〜2)
    RM_TRANSIENT() float timerA = 0;
    RM_TRANSIENT() float timerB = 0;
    RM_TRANSIENT() float spin = 0;        // 渦の向き

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::stg
