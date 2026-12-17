// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: レース)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// レースの車: 部品「乗り物」の付いた車を走らせる。CPU はチェックポイントを追ってハンドルとアクセルを決め、遊ぶ人の車は
// 入力で走る。スタートの前とゴールの後はレースのゲームが決める (前はブレーキ・後はゆっくり走り続ける)。
// 周と順位はレースのゲームが数える (車は自分の進みを持つだけ)。
#pragma once

#include "RM.h"
#include "RMRace.h"

#include <string>
#include <vector>

namespace rm::race {

RM_SCRIPT(Label="レースの車")
struct RaceCar {
    RM_PROPERTY(Edit, Label="名前", Tooltip="順位の表に出す名前") std::string name = "CPU";
    RM_PROPERTY(Edit, Label="CPU", Tooltip="オン: チェックポイントを追って自分で走る。オフ: 入力で走る (遊ぶ人の車)") bool cpu = true;
    RM_PROPERTY(Edit, Label="一番速い速さ (m/s)", Tooltip="CPU: これより速いとアクセルを離す", Min=1, Max=200) float maxSpeed = 22;
    RM_PROPERTY(Edit, Label="曲がるときの速さ (m/s)", Tooltip="CPU: 大きく曲がるときはこの速さまで落とす", Min=1, Max=200) float cornerSpeed = 14;
    RM_PROPERTY(Edit, Label="横のずれ (m)", Tooltip="CPU: 走る線をチェックポイントの真ん中から右へずらす (- で左)", Min=-50, Max=50) float lane = 0;
    RM_PROPERTY(Edit, Label="先を見る距離 (m)", Tooltip="CPU: 次のチェックポイントにこれより近いと、その次を目指す", Min=0, Max=200) float lookahead = 12;
    RM_PROPERTY(Edit, Label="ハンドルを切る速さ (秒)", Tooltip="遊ぶ人: 真ん中からいっぱいまで切るのにかかる時間 (キーでもなめらかに)", Min=0, Max=5) float steerTime = 0.25f;
    RM_PROPERTY(Edit, Label="アクセルのアクション", Tooltip="遊ぶ人: ゲームの設定の「入力」のアクションの名前。+ で前・- でブレーキとバック") std::string accelAction = "MoveY";
    RM_PROPERTY(Edit, Label="ハンドルのアクション", Tooltip="遊ぶ人: + で右") std::string steerAction = "MoveX";
    RM_PROPERTY(Edit, Label="ハンドブレーキのアクション", Tooltip="遊ぶ人: 空: なし") std::string handBrakeAction = "Jump";

    RM_TRANSIENT() int mode = 0;                  // 0: スタート前 (ブレーキ) / 1: 走る / 2: ゴールの後 (ゆっくり自分で走る)
    RM_TRANSIENT() std::vector<rm::Vec3> points;  // チェックポイントの位置 (レースのゲームが入れる)
    RM_TRANSIENT() Progress progress;
    RM_TRANSIENT() float steerNow = 0;
    RM_TRANSIENT() float stuck = 0;               // CPU: ほとんど動いていない秒
    RM_TRANSIENT() float backing = 0;             // CPU: 抜け出すためにバックする残りの秒

    void Tick(rm::Entity self, float dt);
    // 自分で走る (CPU とゴールの後)。
    void AutoDrive(rm::Entity self, float dt, float topSpeed);
};

}  // namespace rm::race
