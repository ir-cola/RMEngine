// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: レース)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// レースのゲーム: スタートの数え (3・2・1・GO)、チェックポイントを順に通ったか、周とラップの時間、合計の時間、順位、
// ベストラップのゴースト、ゴールと結果をまとめて持つ。シーンに 1 つ置く。
//   車は「レースの車」の付いた物 (タグ RaceCar)。チェックポイントは「チェックポイント」の子の順 (最初の子がゴールの線)。
//   ゴースト: 遊ぶ人の車の走りを周ごとに記録し、その周がベストなら名前を付けて残す (rm::Ghost)。次の周から
//   「ゴーストの車」がベストの走りをなぞる。残した走りは次に遊ぶときも出る (セーブと同じフォルダ)。
//   ゴールの後は「やり直しのアクション」でシーンの初めから。
#pragma once

#include "RM.h"
#include "RMRace.h"

#include <string>
#include <vector>

namespace rm::race {

RM_SCRIPT(Label="レースのゲーム")
struct RaceGame {
    RM_PROPERTY(Edit, Label="周の数", Min=1, Max=99) int laps = 3;
    RM_PROPERTY(Edit, Label="チェックポイント", Tooltip="この物の子をチェックポイントにする (子の順に通る。最初の子がゴールの線)") rm::EntityRef checkpoints;
    RM_PROPERTY(Edit, Label="通る半径 (m)", Tooltip="チェックポイントの中心からこれより近くを通ると通ったことにする (上から見て)", Min=0.1, Max=1000) float passRadius = 10;
    RM_PROPERTY(Edit, Label="数える秒", Tooltip="スタートの数え (3 なら 3・2・1・GO)", Min=0, Max=30) float countdown = 3;
    RM_PROPERTY(Edit, Label="遊ぶ人の車", Tooltip="レースの車 (CPU がオフ) の付いた物。空: CPU がオフの最初の車") rm::EntityRef player;
    RM_PROPERTY(Edit, Label="ゴーストの車", Tooltip="ベストラップをなぞる物 (物理の無い見た目だけの車)。空: ゴーストなし") rm::EntityRef ghostCar;
    RM_PROPERTY(Edit, Label="ゴーストの名前", Tooltip="ベストラップの走りを残す名前 (ghost_<名前>.json)") std::string ghostName = "race_best";
    RM_PROPERTY(Edit, Label="周の文字", Tooltip="UI の文字") rm::EntityRef lapText;
    RM_PROPERTY(Edit, Label="時間の文字", Tooltip="合計の時間と今の周の時間") rm::EntityRef timeText;
    RM_PROPERTY(Edit, Label="ベストの文字") rm::EntityRef bestText;
    RM_PROPERTY(Edit, Label="順位の文字") rm::EntityRef placeText;
    RM_PROPERTY(Edit, Label="速さの文字") rm::EntityRef speedText;
    RM_PROPERTY(Edit, Label="知らせの文字", Tooltip="スタートの数え・ゴールに出す大きな文字") rm::EntityRef messageText;
    RM_PROPERTY(Edit, Label="結果の文字", Tooltip="ゴールの後に順位と時間の表を出す") rm::EntityRef resultText;
    RM_PROPERTY(Edit, Label="やり直しのアクション", Tooltip="ゴールの後に押すと、シーンの初めから") std::string restartAction = "UISubmit";

    RM_TRANSIENT() float time = 0;           // 始めてからの秒 (数えも入れて)
    RM_TRANSIENT() int state = 0;            // 0: 数え / 1: レース / 2: 遊ぶ人がゴールした
    RM_TRANSIENT() int shown = -2;           // 出している数え (3・2・1・0 = GO・-1 = 消した)
    RM_TRANSIENT() std::vector<rm::Entity> cars;
    RM_TRANSIENT() std::vector<rm::Vec3> points;
    RM_TRANSIENT() std::vector<float> lapStart;   // 車ごとの今の周の始まり (レースの秒)
    RM_TRANSIENT() std::vector<float> finishAt;   // 車ごとのゴールの時刻 (レースの秒。まだ: -1)
    RM_TRANSIENT() std::vector<float> lapTimes;   // 遊ぶ人の周の時間
    RM_TRANSIENT() int playerIndex = -1;
    RM_TRANSIENT() float best = 0;                // ベストラップ (秒。無い: 0)
    RM_TRANSIENT() float endTime = 0;

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);

    float RaceTime() const { return time - countdown; }
    void StartGhost();
    void LapDone(int i, float lapTime);
    void Finish(int i);
    std::vector<Runner> Runners() const;
    void ShowResults();
    void UpdateTexts();
};

}  // namespace rm::race
