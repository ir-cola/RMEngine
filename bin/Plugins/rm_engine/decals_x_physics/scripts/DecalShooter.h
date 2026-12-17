// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン デカール × 物理)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 弾の跡を撃つ: カメラ (など) に付ける。撃つ操作 (既定: アクション Fire = マウスの左・Z) で、マウスの所 (マウスがゲームの上に
// 無いときは自分の前) へ光線を飛ばし、当たった面に「見本」の部品「デカール」で弾の跡を貼る (rm::Decals::Stamp)。
// 始まってすぐ、自分の前に「初めに貼る数」だけ撃つ (見本)。当たるのはコライダーのある物 (rm::Physics::Raycast)。
#pragma once

#include "RM.h"

namespace rm::decals_x_physics {

RM_SCRIPT(Label="弾の跡を撃つ")
struct DecalShooter {
    RM_PROPERTY(Edit, Label="見本", Tooltip="部品「デカール」を持つエンティティ。その絵と欄 (残す数・消えるまでの秒) で貼ります") rm::EntityRef look;
    RM_PROPERTY(Edit, Label="届く距離 (m)", Min=0.1, Max=10000) float distance = 100.0f;
    RM_PROPERTY(Edit, Label="大きさのばらつき", Tooltip="0: いつも同じ大きさ / 0.3: 0.7 〜 1.3 倍", Min=0, Max=0.9, Step=0.05) float sizeJitter = 0.3f;
    RM_PROPERTY(Edit, Label="初めに貼る数", Tooltip="始まってすぐ、自分の前 (広がり の角度の中) にこの数だけ撃ちます", Min=0, Max=1000) int startShots = 12;
    RM_PROPERTY(Edit, Label="広がり (度)", Tooltip="初めに撃つ向きのばらつき", Min=0, Max=80) float spread = 25.0f;
    RM_PROPERTY(Edit, Label="撃つアクション", Tooltip="ゲームの設定の「入力」のアクションの名前") std::string action = "Fire";

    RM_TRANSIENT() int startTries = 0;  // 初めの撃ちを試したフレーム (物理の物ができるまで待つ)
    RM_TRANSIENT() bool started = false;

    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::decals_x_physics
