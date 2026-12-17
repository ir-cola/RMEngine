// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// STG のアイテム: 出ると少し跳ねてから下へ落ちる。自機が触れると「STG のゲーム」が拾う (タグ StgItem)。
#pragma once

#include "RM.h"

namespace rm::stg {

RM_ENUM()
enum class StgItemKind {
    RM_ITEM(Label="パワー") Power,
    RM_ITEM(Label="得点") Score,
    RM_ITEM(Label="ボム") Bomb,
    RM_ITEM(Label="残機") Life,
};

RM_SCRIPT(Label="STG のアイテム")
struct StgItem {
    RM_PROPERTY(Edit, Label="種類", Tooltip="パワー: ショットが増える (いっぱいなら得点) / 得点 / ボム: 1 つ増える / 残機: 1 つ増える") StgItemKind kind = StgItemKind::Score;
    RM_PROPERTY(Edit, Label="得点", Tooltip="拾ったときの点 (パワーがいっぱいのときのパワーも)", Min=0, Max=100000000) int score = 500;
    RM_PROPERTY(Edit, Label="当たりの半径 (m)", Min=0, Max=10) float radius = 0.3f;
    RM_PROPERTY(Edit, Label="跳ねる速さ (m/s)", Min=0, Max=100) float popSpeed = 2.5f;
    RM_PROPERTY(Edit, Label="落ちる速さ (m/s)", Min=0, Max=100) float fallSpeed = 1.6f;
    RM_PROPERTY(Edit, Label="重力 (m/s²)", Min=0, Max=100) float gravity = 4;

    RM_TRANSIENT() float vy = 0;  // 今の縦の速さ

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::stg
