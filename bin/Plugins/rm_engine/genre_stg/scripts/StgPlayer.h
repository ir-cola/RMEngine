// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// STG の自機: 動きは「簡易移動 (2D 上から)」に任せ (低速と当たりの印も)、ここは動ける所に収める・撃つ・無敵の間の
// 点滅をする。パワー (1〜4) でショットが増える。当たり・ボム・残機は「STG のゲーム」が数える (タグ Player)。
#pragma once

#include "RM.h"

#include <string>

namespace rm::stg {

RM_SCRIPT(Label="STG の自機")
struct StgPlayer {
    RM_PROPERTY(Edit, Label="ショット", Tooltip="撃つ弾の Prefab (STG の弾の付いた物。自機の弾はオン)") rm::PrefabRef shot;
    RM_PROPERTY(Edit, Label="ショットの速さ (m/s)", Min=0, Max=200) float shotSpeed = 14;
    RM_PROPERTY(Edit, Label="撃つ間 (秒)", Min=0.01, Max=10) float shotInterval = 0.07f;
    RM_PROPERTY(Edit, Label="パワー", Tooltip="1〜4。ショットの本数", Min=1, Max=4) int power = 1;
    RM_PROPERTY(Edit, Label="パワーの上限", Min=1, Max=4) int maxPower = 4;
    RM_PROPERTY(Edit, Label="当たりの半径 (m)", Tooltip="敵の弾に当たる円 (小さいほどよけやすい)", Min=0, Max=10) float hitRadius = 0.07f;
    RM_PROPERTY(Edit, Label="拾う半径 (m)", Tooltip="アイテムを拾う円", Min=0, Max=10) float pickupRadius = 0.6f;
    RM_PROPERTY(Edit, Label="動ける所 (左下)") rm::Vec2 areaMin{-4.1f, -4.6f};
    RM_PROPERTY(Edit, Label="動ける所 (右上)") rm::Vec2 areaMax{4.1f, 4.6f};
    RM_PROPERTY(Edit, Label="撃つアクション", Tooltip="ゲームの設定の「入力」のアクションの名前 (押している間撃つ)") std::string fireAction = "Fire";
    RM_PROPERTY(Edit, Label="点滅させる物", Tooltip="無敵の間に点滅させる物 (自機の体)。空: 点滅しない") rm::EntityRef body;
    RM_PROPERTY(Edit, Label="点滅の速さ (回/秒)", Min=0, Max=60) float blinkRate = 8;

    RM_TRANSIENT() float cooldown = 0;    // 次に撃てるまで
    RM_TRANSIENT() float invincible = 0;  // 無敵の残りの秒 (「STG のゲーム」が決める)
    RM_TRANSIENT() float blinkTime = 0;
    RM_TRANSIENT() bool shown = true;     // 体を見せている

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::stg
