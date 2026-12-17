// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 3D アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 3D アクションのゲーム: 遊ぶ人の体力と攻撃 (前の扇の敵に当たる・剣を振る)、やられた後の無敵の点滅、落ちたら戻る、
// 雑魚を全部倒すと門が開く、ボスの体力のバー、クリアとゲームオーバー、やり直しをまとめて持つ。シーンに 1 つ置く
// (タグ A3Game)。敵 (3D アクションの敵・ボス) はタグ A3Enemy、遊ぶ人はタグ Player。
// 動きは 簡易移動 (3D) と 簡易カメラ に任せる (このスクリプトは動かさない)。
#pragma once

#include "RM.h"

#include <string>

namespace rm::action3d {

RM_SCRIPT(Label="3D アクションのゲーム")
struct A3Game {
    RM_PROPERTY(Edit, Label="遊ぶ人", Tooltip="物理の「キャラクター」と簡易移動の付いた物 (位置が足元)") rm::EntityRef player;
    RM_PROPERTY(Edit, Label="点滅させる物", Tooltip="やられた後の無敵の間に点滅させる物 (遊ぶ人の体)。空: 点滅しない") rm::EntityRef body;
    RM_PROPERTY(Edit, Label="剣", Tooltip="攻撃で振る物 (Y で回す。遊ぶ人の子)。空: 振らない") rm::EntityRef sword;
    RM_PROPERTY(Edit, Label="体力", Min=1, Max=99) int maxHp = 5;
    RM_PROPERTY(Edit, Label="攻撃の距離 (m)", Min=0, Max=100) float attackRange = 2.4f;
    RM_PROPERTY(Edit, Label="攻撃の広さ", Tooltip="前との内積の下限 (1: 真ん前だけ・0: 横まで)", Min=-1, Max=1) float attackDot = 0.25f;
    RM_PROPERTY(Edit, Label="攻撃の強さ", Min=0, Max=1000) int attackDamage = 1;
    RM_PROPERTY(Edit, Label="振る時間 (秒)", Min=0.01, Max=5) float swingTime = 0.22f;
    RM_PROPERTY(Edit, Label="次の攻撃まで (秒)", Min=0, Max=5) float attackCooldown = 0.35f;
    RM_PROPERTY(Edit, Label="やられた後の無敵 (秒)", Min=0, Max=60) float hitInvincible = 1.2f;
    RM_PROPERTY(Edit, Label="落ちる高さ (m)", Tooltip="足がこれより下に行くと、最後に立っていた所に戻る (体力 -1)", Min=-100000, Max=100000) float killY = -8;
    RM_PROPERTY(Edit, Label="門", Tooltip="ボスの前の門。雑魚 (3D アクションの敵) を全部倒すと消える。空: 門なし") rm::EntityRef gate;
    RM_PROPERTY(Edit, Label="ボスの体力のバー", Tooltip="UI のバー。ボスと戦っている間だけ見せる (親ごと)") rm::EntityRef bossBar;
    RM_PROPERTY(Edit, Label="切った飾り", Tooltip="攻撃が当たった所に出す Prefab") rm::PrefabRef slash;
    RM_PROPERTY(Edit, Label="体力のバー", Tooltip="UI のバー") rm::EntityRef hpBar;
    RM_PROPERTY(Edit, Label="体力の文字", Tooltip="UI の文字") rm::EntityRef hpText;
    RM_PROPERTY(Edit, Label="敵の文字", Tooltip="残りの雑魚の数") rm::EntityRef enemiesText;
    RM_PROPERTY(Edit, Label="得点の文字") rm::EntityRef scoreText;
    RM_PROPERTY(Edit, Label="知らせの文字", Tooltip="始め・門・クリア・ゲームオーバーに出す大きな文字") rm::EntityRef messageText;
    RM_PROPERTY(Edit, Label="攻撃のアクション", Tooltip="ゲームの設定の「入力」のアクションの名前") std::string attackAction = "Fire";
    RM_PROPERTY(Edit, Label="やり直しのアクション", Tooltip="クリアとゲームオーバーの後に押すと、シーンの初めから") std::string restartAction = "Restart";

    RM_TRANSIENT() int hp = 0;
    RM_TRANSIENT() int state = 0;            // 0: 遊んでいる / 1: クリア / 2: ゲームオーバー
    RM_TRANSIENT() float time = 0;
    RM_TRANSIENT() float endTime = 0;
    RM_TRANSIENT() float messageLeft = 0;
    RM_TRANSIENT() float invincible = 0;
    RM_TRANSIENT() float swing = 0;
    RM_TRANSIENT() float cooldown = 0;
    RM_TRANSIENT() float groundedFor = 0;
    RM_TRANSIENT() rm::Vec3 safe{0, 0, 0};
    RM_TRANSIENT() bool gateOpen = false;
    RM_TRANSIENT() int enemiesLeft = -1;
    RM_TRANSIENT() rm::Entity boss;          // 戦っているボス
    RM_TRANSIENT() long long score = 0;

    // シーンのゲーム (タグ A3Game)。無い: nullptr。
    static A3Game* Find() {
        const rm::Entity e = rm::FindWithTag("A3Game");
        return e.Valid() ? e.GetScript<A3Game>() : nullptr;
    }
    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
    // 遊ぶ人に傷 (無敵の間・終わった後は何もしない)。
    void HurtPlayer(int damage, rm::Vec3 from);
    // 回復 (いっぱいなら false: 拾わない)。
    bool HealPlayer(int amount);
    void BossAwake(rm::Entity b);

    void Attack();
    void Say(const std::string& text, float seconds);
    void UpdateTexts();
};

}  // namespace rm::action3d
