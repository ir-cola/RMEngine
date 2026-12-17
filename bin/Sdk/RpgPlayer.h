// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: RPG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// RPG の主人公: 上下左右 (斜めも) に歩く (重力 0 の剛体の速さを決める: 壁に当たる)。会話・戦い・メニューの間は「RPG のゲーム」が
// 止める (frozen)。歩いた距離を数える (草むらで敵に出会う)。
#pragma once

#include "RM.h"

#include <string>

namespace rm::rpg {

RM_SCRIPT(Label="RPG の主人公")
struct RpgPlayer {
    RM_PROPERTY(Edit, Label="歩く速さ (m/s)", Min=0, Max=100) float speed = 4;
    RM_PROPERTY(Edit, Label="横のアクション", Tooltip="ゲームの設定の「入力」のアクションの名前") std::string moveXAction = "MoveX";
    RM_PROPERTY(Edit, Label="縦のアクション") std::string moveYAction = "MoveY";

    RM_TRANSIENT() bool frozen = false;   // 止める (「RPG のゲーム」が決める)
    RM_TRANSIENT() float walked = 0;      // 歩いた距離の合計 (m)
    RM_TRANSIENT() rm::Vec2 last;         // 前のフレームの位置
    RM_TRANSIENT() rm::Vec2 facing{0, -1};  // 向き (話しかける向き)

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::rpg
