// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: パズル)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 箱押しの盤: 面の文字から壁・床・ゴール・箱・自分を Prefab で並べ、矢印 / WASD で 1 マスずつ動く (箱を押す)。
// 一手戻す・やり直し・手数を数える。全部の箱がゴールに乗るとクリアで、決定で次の面へ。計算は RMPuzzle.h。
#pragma once

#include "RM.h"
#include "RM2D.h"
#include "RMPuzzle.h"

#include <string>
#include <vector>

namespace rm::puzzle {

RM_STRUCT(Label="箱押しの面")
struct PuzzleLevel {
    RM_PROPERTY(Edit, Label="名前") std::string name;
    RM_PROPERTY(Edit, Label="行", Tooltip="1 行ずつ。# 壁、空白 床、. ゴール、$ 箱、* ゴールの上の箱、@ 自分、+ ゴールの上の自分") std::vector<std::string> rows;
};

RM_SCRIPT(Label="箱押しの盤")
struct PuzzleBoard {
    RM_PROPERTY(Edit, Label="面", Tooltip="上から順に遊ぶ") std::vector<PuzzleLevel> levels;
    RM_PROPERTY(Edit, Label="最初の面", Tooltip="0 から数える", Min=0, Max=1000) int startLevel = 0;
    RM_PROPERTY(Edit, Label="マスの大きさ (m)", Min=0.01, Max=100) float cellSize = 1;
    RM_PROPERTY(Edit, Label="壁", Tooltip="壁のマスに置く Prefab") rm::PrefabRef wall;
    RM_PROPERTY(Edit, Label="床", Tooltip="壁の内側の床に置く Prefab") rm::PrefabRef floor;
    RM_PROPERTY(Edit, Label="ゴール", Tooltip="ゴールのマスに置く Prefab") rm::PrefabRef goal;
    RM_PROPERTY(Edit, Label="箱", Tooltip="箱の Prefab (色はゴールの上で変わる)") rm::PrefabRef box;
    RM_PROPERTY(Edit, Label="自分", Tooltip="自分の Prefab") rm::PrefabRef player;
    RM_PROPERTY(Edit, Label="箱の色") rm::Color boxColor{0.85f, 0.6f, 0.3f, 1};
    RM_PROPERTY(Edit, Label="ゴールの上の箱の色") rm::Color doneColor{0.4f, 0.85f, 0.45f, 1};
    RM_PROPERTY(Edit, Label="動く時間 (秒)", Tooltip="1 マス動く見た目の時間。0: すぐ", Min=0, Max=10) float moveTime = 0.08f;
    RM_PROPERTY(Edit, Label="カメラを合わせる", Tooltip="面の大きさに合わせてカメラの見える大きさを変える") bool fitCamera = true;
    RM_PROPERTY(Edit, Label="カメラの余白 (マス)", Min=0, Max=100) float cameraMargin = 1.5f;
    RM_PROPERTY(Edit, Label="面の文字", Tooltip="「面 1 / 3  名前」を出す文字") rm::EntityRef levelText;
    RM_PROPERTY(Edit, Label="手数の文字", Tooltip="手数と、ゴールに乗った箱の数を出す文字") rm::EntityRef movesText;
    RM_PROPERTY(Edit, Label="知らせの文字", Tooltip="クリアを出す文字") rm::EntityRef messageText;
    RM_PROPERTY(Edit, Label="横のアクション", Tooltip="ゲームの設定の「入力」のアクションの名前") std::string moveXAction = "MoveX";
    RM_PROPERTY(Edit, Label="縦のアクション") std::string moveYAction = "MoveY";
    RM_PROPERTY(Edit, Label="一手戻すアクション") std::string undoAction = "Undo";
    RM_PROPERTY(Edit, Label="やり直すアクション") std::string restartAction = "Restart";
    RM_PROPERTY(Edit, Label="次の面のアクション", Tooltip="クリアの後に押す") std::string nextAction = "UISubmit";

    RM_TRANSIENT() int index = 0;               // 今の面
    RM_TRANSIENT() Board board;                 // 今の盤
    RM_TRANSIENT() Board start;                 // 面の始め (やり直す)
    RM_TRANSIENT() std::vector<Step> history;   // 一手戻すための記録 (= 手数)
    RM_TRANSIENT() std::vector<rm::Entity> tiles;  // 壁・床・ゴール (面を変えると消す)
    RM_TRANSIENT() std::vector<rm::Entity> boxes;  // board.boxes と同じ番号
    RM_TRANSIENT() rm::Entity me;
    RM_TRANSIENT() Repeat repeat;
    RM_TRANSIENT() bool cleared = false;
    RM_TRANSIENT() bool loaded = false;

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);

    // 面 i を並べる (前の面の物は消す)。
    void Load(rm::Entity self, int i);
    // 盤のとおりに見た目を置く (snap: すぐ。false: 動く時間で寄せる)。
    void Place(bool snap, float dt);
    void ShowStatus();
};

}  // namespace rm::puzzle
