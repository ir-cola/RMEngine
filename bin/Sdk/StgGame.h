// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// STG のゲーム: 面の進み (時刻の波で敵を出す・最後にボス)、当たり (自機の弾と敵・敵の弾と自機・アイテム。どれも円)、
// 得点・残機・ボム・パワー、クリアとゲームオーバー、やり直しをまとめて持つ。シーンに 1 つ置く。
//   ボム: 画面の敵の弾を消し、画面の敵に大きな傷を与え、少しの間無敵になる。
//   やられる: 敵の弾を消し、パワーが 1 つ下がって、少しの間無敵。残機が 0 で当たるとゲームオーバー。
//   ボスを倒すとクリア。クリアとゲームオーバーの後は「やり直しのアクション」で面の初めから。
#pragma once

#include "RM.h"

#include <string>
#include <vector>

namespace rm::stg {

RM_STRUCT(Label="波")
struct StgWave {
    RM_PROPERTY(Edit, Label="時刻 (秒)", Tooltip="面が始まってから", Min=0, Max=100000) float time = 0;
    RM_PROPERTY(Edit, Label="敵", Tooltip="出す敵の Prefab") rm::PrefabRef enemy;
    RM_PROPERTY(Edit, Label="数", Min=0, Max=1000) int count = 5;
    RM_PROPERTY(Edit, Label="間 (秒)", Tooltip="1 体ずつ出す間", Min=0, Max=600) float interval = 0.4f;
    RM_PROPERTY(Edit, Label="最初の位置", Tooltip="1 体目を出す所 (画面の上の外がよい)") rm::Vec2 start{-3, 5.6f};
    RM_PROPERTY(Edit, Label="1 体ごとのずれ", Tooltip="2 体目からは、前の体からこれだけずらして出す") rm::Vec2 step{1.5f, 0};
};

RM_SCRIPT(Label="STG のゲーム")
struct StgGame {
    RM_PROPERTY(Edit, Label="自機", Tooltip="STG の自機の付いた物") rm::EntityRef player;
    RM_PROPERTY(Edit, Label="波", Tooltip="時刻の順でなくてもよい") std::vector<StgWave> waves;
    RM_PROPERTY(Edit, Label="ボス", Tooltip="ボスの Prefab (STG の敵と STG のボスの付いた物)。空: ボスなし (最後の波の後にクリア)") rm::PrefabRef boss;
    RM_PROPERTY(Edit, Label="ボスが出る時刻 (秒)", Min=0, Max=100000) float bossTime = 40;
    RM_PROPERTY(Edit, Label="ボスが出る所", Tooltip="ボスはここから「止まる所」へ入ってくる") rm::Vec2 bossStart{0, 6.5f};
    RM_PROPERTY(Edit, Label="ボスの体力のバー", Tooltip="UI のバー。ボスが出ている間だけ見せる (親ごと)") rm::EntityRef bossBar;
    RM_PROPERTY(Edit, Label="残機", Tooltip="当たっても続けられる回数", Min=0, Max=99) int lives = 2;
    RM_PROPERTY(Edit, Label="ボム", Min=0, Max=99) int bombs = 3;
    RM_PROPERTY(Edit, Label="ボムの上限", Min=0, Max=99) int maxBombs = 6;
    RM_PROPERTY(Edit, Label="ボムの威力", Min=0, Max=100000) int bombDamage = 30;
    RM_PROPERTY(Edit, Label="ボムの無敵 (秒)", Min=0, Max=60) float bombInvincible = 3;
    RM_PROPERTY(Edit, Label="やられた後の無敵 (秒)", Min=0, Max=60) float hitInvincible = 3;
    RM_PROPERTY(Edit, Label="ボムの光", Tooltip="ボムで自機の所に出す Prefab") rm::PrefabRef bombFlash;
    RM_PROPERTY(Edit, Label="爆発", Tooltip="敵が倒れた所・自機がやられた所に出す Prefab") rm::PrefabRef explosion;
    RM_PROPERTY(Edit, Label="大きな爆発", Tooltip="ボスが倒れた所に出す Prefab。空: 爆発") rm::PrefabRef bigExplosion;
    RM_PROPERTY(Edit, Label="得点の文字", Tooltip="UI の文字") rm::EntityRef scoreText;
    RM_PROPERTY(Edit, Label="残機の文字") rm::EntityRef livesText;
    RM_PROPERTY(Edit, Label="ボムの文字") rm::EntityRef bombsText;
    RM_PROPERTY(Edit, Label="パワーの文字") rm::EntityRef powerText;
    RM_PROPERTY(Edit, Label="知らせの文字", Tooltip="面の初め・クリア・ゲームオーバーに出す大きな文字") rm::EntityRef messageText;
    RM_PROPERTY(Edit, Label="ボムのアクション", Tooltip="ゲームの設定の「入力」のアクションの名前") std::string bombAction = "Bomb";
    RM_PROPERTY(Edit, Label="やり直しのアクション", Tooltip="クリアとゲームオーバーの後に押すと、面の初めから") std::string restartAction = "Fire";

    RM_TRANSIENT() float time = 0;           // 面が始まってからの秒
    RM_TRANSIENT() int state = 0;            // 0: 遊んでいる / 1: クリア / 2: ゲームオーバー
    RM_TRANSIENT() float endTime = 0;        // クリア・ゲームオーバーからの秒
    RM_TRANSIENT() long long score = 0;
    RM_TRANSIENT() int lifeLeft = 0;
    RM_TRANSIENT() int bombLeft = 0;
    RM_TRANSIENT() std::vector<int> spawned;  // 波ごとに出した数
    RM_TRANSIENT() bool bossOut = false;
    RM_TRANSIENT() rm::EntityRef bossEntity;
    RM_TRANSIENT() std::string shownText;     // 前に書いた文字 (変わったときだけ書く)

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);

    // 中で使う (ほかのスクリプトからも呼べる)。
    void AddScore(long long points);
    void Kill(rm::Entity enemy, bool byBomb);
    void HitPlayer();
    void UseBomb();
    void End(bool clear);
    void ShowStatus();
};

}  // namespace rm::stg
