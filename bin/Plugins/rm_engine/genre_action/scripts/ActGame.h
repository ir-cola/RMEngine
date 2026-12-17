// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 横アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 横アクションのゲーム: 自分 (物理のキャラクター + 簡易移動 (2D 横から)) と敵・拾う物・中間地点・ゴールの当たりを見て、
// 踏む・やられる・穴に落ちる・残機・中間地点から出直す・コイン・クリア・ゲームオーバー・やり直しをする。計算は RMAction.h。
#pragma once

#include "RM.h"

#include <string>

namespace rm::action {

RM_SCRIPT(Label="横アクションのゲーム")
struct ActGame {
    RM_PROPERTY(Edit, Label="自分", Tooltip="物理の「キャラクター」の付いた物 (位置が足元)") rm::EntityRef player;
    RM_PROPERTY(Edit, Label="点滅させる物", Tooltip="やられた後の無敵の間に点滅させる物 (自分の体)。空: 点滅しない") rm::EntityRef body;
    RM_PROPERTY(Edit, Label="残機", Tooltip="やられても続けられる回数", Min=0, Max=99) int lives = 3;
    RM_PROPERTY(Edit, Label="落ちる高さ (m)", Tooltip="足がこれより下に行くと、穴に落ちてやられる") float killY = -6;
    RM_PROPERTY(Edit, Label="踏んだ後に跳ねる速さ (m/s)", Min=0, Max=100) float stompBounce = 8;
    RM_PROPERTY(Edit, Label="出直した後の無敵 (秒)", Min=0, Max=60) float hitInvincible = 2;
    RM_PROPERTY(Edit, Label="出直すまで (秒)", Tooltip="やられてから中間地点 (かスタート) に出てくるまで", Min=0, Max=60) float respawnDelay = 1;
    RM_PROPERTY(Edit, Label="残機が増えるコインの数", Tooltip="このコインを集めるごとに残機 +1。0: 増えない", Min=0, Max=10000) int coinsForLife = 50;
    RM_PROPERTY(Edit, Label="倒した敵", Tooltip="踏んだ敵の所に出す Prefab (横アクションの消える飾り)") rm::PrefabRef defeated;
    RM_PROPERTY(Edit, Label="拾った光", Tooltip="拾った所に出す Prefab") rm::PrefabRef sparkle;
    RM_PROPERTY(Edit, Label="やられた", Tooltip="自分がやられた所に出す Prefab") rm::PrefabRef down;
    RM_PROPERTY(Edit, Label="得点の文字", Tooltip="UI の文字") rm::EntityRef scoreText;
    RM_PROPERTY(Edit, Label="コインの文字") rm::EntityRef coinsText;
    RM_PROPERTY(Edit, Label="残機の文字") rm::EntityRef livesText;
    RM_PROPERTY(Edit, Label="知らせの文字", Tooltip="スタート・クリア・ゲームオーバーに出す大きな文字") rm::EntityRef messageText;
    RM_PROPERTY(Edit, Label="やり直しのアクション", Tooltip="クリアとゲームオーバーの後に押すと、面の初めから") std::string restartAction = "UISubmit";

    RM_TRANSIENT() int state = 0;           // 0: 遊んでいる / 1: やられて待つ / 2: クリア / 3: ゲームオーバー
    RM_TRANSIENT() float time = 0;          // 面が始まってから
    RM_TRANSIENT() float wait = 0;          // 今の state になってからの秒
    RM_TRANSIENT() long long score = 0;
    RM_TRANSIENT() int coins = 0;
    RM_TRANSIENT() int lifeLeft = 0;
    RM_TRANSIENT() float invincible = 0;
    RM_TRANSIENT() rm::Vec2 respawn;        // 出直す所 (足元)
    RM_TRANSIENT() std::string respawnName; // 出直す所の名前 (知らせ)
    RM_TRANSIENT() bool hasCheckpoint = false;
    RM_TRANSIENT() float prevFeet = 0;      // 前のフレームの足の高さ (縦の速さ)
    RM_TRANSIENT() bool shown = true;
    RM_TRANSIENT() std::string shownText;   // 知らせの文字に出しているもの

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);

    void Die(const char* why);
    void Respawn();
    void Finish(bool clear);
    void ShowStatus();
    void Message(const std::string& text);
};

}  // namespace rm::action
