// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 横アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 横アクションの敵: 歩く (行ったり来たり)・跳ねる・飛ぶ (ふわふわしながら行ったり来たり)。踏めるかどうかを選べる (トゲは
// 踏めない)。当たりと倒すのは「横アクションのゲーム」がする (タグ ActEnemy)。地形とはぶつからない (動ける幅で決める)。
#pragma once

#include "RM.h"

namespace rm::action {

RM_ENUM(Label="敵の動き")
enum class ActMove {
    RM_ITEM(Label="歩く") Walk,
    RM_ITEM(Label="跳ねる") Hop,
    RM_ITEM(Label="空を飛ぶ") Fly,
    RM_ITEM(Label="動かない") None,
};

RM_SCRIPT(Label="横アクションの敵")
struct ActEnemy {
    RM_PROPERTY(Edit, Label="動き") ActMove move = ActMove::Walk;
    RM_PROPERTY(Edit, Label="速さ (m/s)", Tooltip="横に動く速さ", Min=0, Max=100) float speed = 1.5f;
    RM_PROPERTY(Edit, Label="左へ動ける幅 (m)", Tooltip="始めの所から", Min=0, Max=1000) float left = 2;
    RM_PROPERTY(Edit, Label="右へ動ける幅 (m)", Min=0, Max=1000) float right = 2;
    RM_PROPERTY(Edit, Label="跳ねる間 (秒)", Tooltip="跳ねる: 1 回の跳びの長さ", Min=0.05, Max=60) float hopTime = 1.2f;
    RM_PROPERTY(Edit, Label="跳ねる高さ (m)", Min=0, Max=100) float hopHeight = 2;
    RM_PROPERTY(Edit, Label="ふわふわの間 (秒)", Tooltip="飛ぶ: 上下に 1 往復する長さ", Min=0.05, Max=60) float bobTime = 2;
    RM_PROPERTY(Edit, Label="ふわふわの幅 (m)", Min=0, Max=100) float bobHeight = 0.6f;
    RM_PROPERTY(Edit, Label="当たりの大きさ (半分, m)") rm::Vec2 half{0.4f, 0.35f};
    RM_PROPERTY(Edit, Label="当たりの真ん中のずれ (m)", Tooltip="位置からの。足元が位置なら y を当たりの半分に") rm::Vec2 offset{0, 0.35f};
    RM_PROPERTY(Edit, Label="踏める", Tooltip="オフ: 踏むとやられる (トゲ)") bool stompable = true;
    RM_PROPERTY(Edit, Label="得点", Min=0, Max=1000000) int score = 200;
    RM_PROPERTY(Edit, Label="向きで左右反転", Tooltip="進む向きへ Transform 2D の大きさ X を裏返す") bool faceMove = true;

    RM_TRANSIENT() rm::Vec2 home;  // 始めの所
    RM_TRANSIENT() int dir = -1;   // 進む向き (+1: 右)
    RM_TRANSIENT() float time = 0;
    RM_TRANSIENT() float x = 0;    // 横の位置 (行ったり来たり)

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
    // 当たりの箱の真ん中 (世界の座標)。
    rm::Vec2 Center(rm::Entity self) const;
};

}  // namespace rm::action
