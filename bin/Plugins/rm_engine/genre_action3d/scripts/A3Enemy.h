// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 3D アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 3D アクションの敵: 物理の「キャラクター」の付いた敵。遊ぶ人 (タグ Player) が見える距離に入ると追いかけ、近づくと
// ためてから前を攻撃する。攻撃を受けると光って弾き飛ばされ、体力が 0 で消える (回復の物を落とすことがある)。
// 当たりと得点は 3D アクションのゲームがまとめる (敵は自分の動きと体力を持つ)。
#pragma once

#include "RM.h"

namespace rm::action3d {

RM_SCRIPT(Label="3D アクションの敵")
struct A3Enemy {
    RM_PROPERTY(Edit, Label="体力", Min=1, Max=100000) int hp = 3;
    RM_PROPERTY(Edit, Label="速さ (m/s)", Tooltip="追いかける速さ", Min=0, Max=100) float speed = 2.5f;
    RM_PROPERTY(Edit, Label="見える距離 (m)", Tooltip="遊ぶ人がこれより近いと追いかける", Min=0, Max=1000) float sight = 9;
    RM_PROPERTY(Edit, Label="攻撃の距離 (m)", Tooltip="これより近いと攻撃する", Min=0, Max=100) float reach = 1.6f;
    RM_PROPERTY(Edit, Label="ためる時間 (秒)", Tooltip="攻撃の前に止まって光る間 (避ける時間)", Min=0, Max=10) float windup = 0.6f;
    RM_PROPERTY(Edit, Label="次の攻撃まで (秒)", Min=0, Max=60) float cooldown = 1.2f;
    RM_PROPERTY(Edit, Label="攻撃の強さ", Tooltip="遊ぶ人の体力を減らす数", Min=0, Max=100) int damage = 1;
    RM_PROPERTY(Edit, Label="体", Tooltip="光らせる物 (メッシュの付いた子)。空: 自分") rm::EntityRef body;
    RM_PROPERTY(Edit, Label="ためる色") rm::Color windupColor{1, 0.85f, 0.2f, 1};
    RM_PROPERTY(Edit, Label="回復を落とす割合", Tooltip="倒れたときに「落とす物」を出す割合 (0..1)", Min=0, Max=1) float dropChance = 0.35f;
    RM_PROPERTY(Edit, Label="落とす物", Tooltip="倒れた所に出す Prefab (回復のハートなど)。空: なし") rm::PrefabRef drop;
    RM_PROPERTY(Edit, Label="倒れた飾り", Tooltip="倒れた所に出す Prefab") rm::PrefabRef defeated;
    RM_PROPERTY(Edit, Label="得点", Min=0, Max=1000000) int score = 100;

    RM_TRANSIENT() int state = 0;            // 0: 待つ / 1: 追う / 2: ためる / 3: 休む
    RM_TRANSIENT() float timer = 0;
    RM_TRANSIENT() float stun = 0;           // 弾き飛ばされている残りの秒
    RM_TRANSIENT() rm::Vec3 knock{0, 0, 0};  // 弾き飛ばされている間の横の速さ
    RM_TRANSIENT() float flash = 0;          // 白く光る残りの秒
    RM_TRANSIENT() rm::Color baseColor{1, 1, 1, 1};
    RM_TRANSIENT() float yaw = 0;
    RM_TRANSIENT() int startHp = 0;

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
    // 攻撃を受けた (from: 攻撃した所)。倒れたら true (消える)。
    bool Hurt(rm::Entity self, int amount, rm::Vec3 from);
    rm::Entity Body(rm::Entity self) const { return body.id != 0 ? rm::Entity(body) : self; }
};

}  // namespace rm::action3d
