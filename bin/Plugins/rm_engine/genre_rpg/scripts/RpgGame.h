// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: RPG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// RPG のゲーム: 主人公の強さ (レベル・経験値・体力・お金・薬)、会話の窓と「はい / いいえ」、草むらで敵に出会う、コマンドの
// 戦い (たたかう・くすり・にげる)、宿屋・道具屋、メニュー (つよさ・セーブ・ロード)。強さは部品の値なので、部品
// 「セーブする」(全部の部品の値) を付けると世界のセーブに入る。計算は RMRpg.h。
#pragma once

#include "RM.h"
#include "RMRpg.h"

#include <string>
#include <vector>

namespace rm::rpg {

RM_STRUCT(Label="RPG の敵")
struct RpgEnemy {
    RM_PROPERTY(Edit, Label="名前") std::string name = "スライム";
    RM_PROPERTY(Edit, Label="レベル", Min=1, Max=99) int level = 1;
    RM_PROPERTY(Edit, Label="体力", Min=1, Max=99999) int hp = 12;
    RM_PROPERTY(Edit, Label="攻撃", Min=0, Max=9999) int attack = 6;
    RM_PROPERTY(Edit, Label="防御", Min=0, Max=9999) int defense = 1;
    RM_PROPERTY(Edit, Label="経験値", Min=0, Max=99999) int exp = 4;
    RM_PROPERTY(Edit, Label="お金 (G)", Min=0, Max=99999) int gold = 3;
    RM_PROPERTY(Edit, Label="色", Tooltip="戦いの画面の敵の絵の色") rm::Color color{0.4f, 0.7f, 1, 1};
};

RM_STRUCT(Label="RPG の場所 (四角)")
struct RpgArea {
    RM_PROPERTY(Edit, Label="左下 (m)") rm::Vec2 min;
    RM_PROPERTY(Edit, Label="右上 (m)") rm::Vec2 max;
};

RM_SCRIPT(Label="RPG のゲーム")
struct RpgGame {
    // --- 主人公の強さ (セーブに入る) ---
    RM_PROPERTY(Edit, Label="主人公の名前") std::string heroName = "ゆうしゃ";
    RM_PROPERTY(Edit, Label="レベル", Min=1, Max=99) int level = 1;
    RM_PROPERTY(Edit, Label="経験値", Min=0, Max=9999999) int exp = 0;
    RM_PROPERTY(Edit, Label="最大の体力", Min=1, Max=99999) int maxHp = 30;
    RM_PROPERTY(Edit, Label="体力", Min=0, Max=99999) int hp = 30;
    RM_PROPERTY(Edit, Label="攻撃", Min=0, Max=9999) int attack = 8;
    RM_PROPERTY(Edit, Label="防御", Min=0, Max=9999) int defense = 3;
    RM_PROPERTY(Edit, Label="お金 (G)", Min=0, Max=9999999) int gold = 20;
    RM_PROPERTY(Edit, Label="薬", Tooltip="持っている数", Min=0, Max=99) int potions = 1;
    RM_PROPERTY(Edit, Label="薬で回復する量", Min=0, Max=99999) int potionHeal = 30;
    // --- 出会い ---
    RM_PROPERTY(Edit, Label="主人公", Tooltip="RPG の主人公の付いた物") rm::EntityRef player;
    RM_PROPERTY(Edit, Label="敵が出る場所", Tooltip="草むら。この四角の中を歩くと敵に出会う") std::vector<RpgArea> encounterAreas;
    RM_PROPERTY(Edit, Label="出る敵", Tooltip="出会うと、この中から 1 つ") std::vector<RpgEnemy> enemies;
    RM_PROPERTY(Edit, Label="出会うまでの安全な距離 (m)", Tooltip="戦いの後、これだけ歩くまでは出会わない", Min=0, Max=1000) float safeDistance = 4;
    RM_PROPERTY(Edit, Label="出会う割合 (1 m ごと)", Min=0, Max=100) float encounterRate = 0.12f;
    RM_PROPERTY(Edit, Label="負けた後に戻る所", Tooltip="宿屋の前など (足元)") rm::Vec2 homePoint;
    // --- 画面 (UI) ---
    RM_PROPERTY(Edit, Label="強さの文字", Tooltip="レベル・体力・お金・薬を出す UI の文字") rm::EntityRef statusText;
    RM_PROPERTY(Edit, Label="会話の窓", Tooltip="会話・知らせの間だけ出す物 (親)") rm::EntityRef window;
    RM_PROPERTY(Edit, Label="会話の文字") rm::EntityRef windowText;
    RM_PROPERTY(Edit, Label="選択の窓", Tooltip="はい / いいえ・メニューの間だけ出す物") rm::EntityRef choiceWindow;
    RM_PROPERTY(Edit, Label="選択の文字") rm::EntityRef choiceText;
    RM_PROPERTY(Edit, Label="戦いの画面", Tooltip="戦いの間だけ出す物 (親)") rm::EntityRef battleScreen;
    RM_PROPERTY(Edit, Label="敵の名前の文字") rm::EntityRef enemyNameText;
    RM_PROPERTY(Edit, Label="敵の体力のバー") rm::EntityRef enemyHpBar;
    RM_PROPERTY(Edit, Label="敵の絵", Tooltip="UI の絵 (色を敵の色にする)") rm::EntityRef enemyImage;
    // --- 入力 ---
    RM_PROPERTY(Edit, Label="決定のアクション", Tooltip="ゲームの設定の「入力」のアクションの名前") std::string submitAction = "UISubmit";
    RM_PROPERTY(Edit, Label="取り消しのアクション", Tooltip="歩いている間はメニューを開く") std::string cancelAction = "UICancel";
    RM_PROPERTY(Edit, Label="上のアクション") std::string upAction = "UIUp";
    RM_PROPERTY(Edit, Label="下のアクション") std::string downAction = "UIDown";
    RM_PROPERTY(Edit, Label="セーブのスロット", Min=0, Max=99) int saveSlot = 1;

    // --- 動いている間 ---
    RM_TRANSIENT() int mode = 0;                  // 0: 歩く / 1: 会話 / 2: 選択 / 3: 戦いのコマンド
    RM_TRANSIENT() std::vector<std::string> pages;  // 会話の残りのページ
    RM_TRANSIENT() int then = 0;                  // 会話の後にすること (RpgGame.cpp の Then)
    RM_TRANSIENT() std::vector<std::string> options;
    RM_TRANSIENT() int cursor = 0;
    RM_TRANSIENT() int asking = 0;                // 何を選んでいるか (RpgGame.cpp の Ask)
    RM_TRANSIENT() int npcPrice = 0;              // 話している宿屋・道具屋の値段
    RM_TRANSIENT() bool inBattle = false;
    RM_TRANSIENT() RpgEnemy foe;                  // 戦っている敵
    RM_TRANSIENT() int foeHp = 0;
    RM_TRANSIENT() float walkedSince = 0;         // 前の戦いの後に歩いた距離
    RM_TRANSIENT() float lastWalked = 0;
    RM_TRANSIENT() std::string shownStatus;

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);

    void Say(std::vector<std::string> text, int next);
    void Ask(const std::string& question, std::vector<std::string> choices, int what);
    void ShowPage();
    void ShowChoice();
    void Close();
    void Picked(int option);
    void Next(int what);
    void StartBattle();
    void EndBattle();
    void Command(int option);
    void ShowStatus();
    void Talk(rm::Entity npc);
    Stats GetStats() const;
    void SetStats(const Stats& s);
};

}  // namespace rm::rpg
