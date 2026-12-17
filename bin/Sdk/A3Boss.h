// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 3D アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 3D アクションのボス: 物理の「キャラクター」の付いた大きな敵。遊ぶ人が「起きる距離」に入ると目を覚まし、2 つの攻撃を
// 繰り返す:
//   たたきつけ: 近いと止まってため (足元に輪が広がる)、輪の中の遊ぶ人に大きな傷
//   突進: 離れていると向きを決めてため、まっすぐ走る (当たると傷)。壁か時間で止まる
// 体力が半分を切ると怒って (段階 2)、速く・ためが短くなる。倒れると 3D アクションのゲームがクリアにする。
#pragma once

#include "RM.h"

namespace rm::action3d {

RM_SCRIPT(Label="3D アクションのボス")
struct A3Boss {
    RM_PROPERTY(Edit, Label="名前", Tooltip="ログと体力のバーに出す") std::string title = "ゴーレム";
    RM_PROPERTY(Edit, Label="体力", Min=1, Max=100000) int hp = 24;
    RM_PROPERTY(Edit, Label="起きる距離 (m)", Tooltip="遊ぶ人がこれより近いと戦いが始まる", Min=0, Max=1000) float wake = 13;
    RM_PROPERTY(Edit, Label="歩く速さ (m/s)", Min=0, Max=100) float speed = 2.2f;
    RM_PROPERTY(Edit, Label="たたきつけの距離 (m)", Tooltip="これより近いとたたきつける", Min=0, Max=100) float slamReach = 3.5f;
    RM_PROPERTY(Edit, Label="たたきつけの半径 (m)", Tooltip="当たる輪の大きさ", Min=0, Max=100) float slamRadius = 3.6f;
    RM_PROPERTY(Edit, Label="たたきつけの強さ", Min=0, Max=100) int slamDamage = 2;
    RM_PROPERTY(Edit, Label="突進の速さ (m/s)", Min=0, Max=200) float chargeSpeed = 12;
    RM_PROPERTY(Edit, Label="突進の長さ (秒)", Min=0, Max=10) float chargeTime = 0.9f;
    RM_PROPERTY(Edit, Label="突進の強さ", Min=0, Max=100) int chargeDamage = 1;
    RM_PROPERTY(Edit, Label="ためる時間 (秒)", Tooltip="段階 2 では 0.7 倍", Min=0, Max=10) float windup = 0.9f;
    RM_PROPERTY(Edit, Label="次の攻撃まで (秒)", Min=0, Max=60) float rest = 1.3f;
    RM_PROPERTY(Edit, Label="体", Tooltip="光らせる物 (メッシュの付いた子)。空: 自分") rm::EntityRef body;
    RM_PROPERTY(Edit, Label="輪", Tooltip="たたきつけの前に広げて見せる物 (平らな円柱など)。ためる間だけ出す") rm::EntityRef ring;
    RM_PROPERTY(Edit, Label="ためる色") rm::Color windupColor{1, 0.5f, 0.2f, 1};
    RM_PROPERTY(Edit, Label="怒った色", Tooltip="段階 2 の元の色") rm::Color angryColor{0.85f, 0.3f, 0.35f, 1};
    RM_PROPERTY(Edit, Label="倒れた飾り", Tooltip="倒れた所に出す Prefab") rm::PrefabRef defeated;
    RM_PROPERTY(Edit, Label="得点", Min=0, Max=1000000) int score = 2000;

    RM_TRANSIENT() bool awake = false;
    RM_TRANSIENT() int maxHp = 0;
    RM_TRANSIENT() int phase = 1;
    RM_TRANSIENT() int state = 0;            // 0: 歩く / 1: たたきつけをためる / 2: 突進をためる / 3: 突進 / 4: 休む
    RM_TRANSIENT() float timer = 0;
    RM_TRANSIENT() float sinceCharge = 0;
    RM_TRANSIENT() bool chargeHit = false;
    RM_TRANSIENT() rm::Vec3 dash{0, 0, 0};
    RM_TRANSIENT() float flash = 0;
    RM_TRANSIENT() float yaw = 0;
    RM_TRANSIENT() rm::Color baseColor{1, 1, 1, 1};
    RM_TRANSIENT() rm::Vec3 ringScale{1, 1, 1};

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
    bool Hurt(rm::Entity self, int amount, rm::Vec3 from);
    rm::Entity Body(rm::Entity self) const { return body.id != 0 ? rm::Entity(body) : self; }
    float Speedup() const { return phase >= 2 ? 1.4f : 1.0f; }
    float Windup() const { return phase >= 2 ? windup * 0.7f : windup; }
};

}  // namespace rm::action3d
