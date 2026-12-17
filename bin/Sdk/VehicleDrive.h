// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 乗り物)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 乗り物の操作: 同じ物の部品「乗り物」を、入力のアクションで運転する (rm::Vehicle::SetInput。動かすのはいつも物理)。
//
//   ほかのスクリプトから:
//     if (auto* drive = self.Get<rm::vehicles::VehicleDrive>()) {
//         drive->enabled = false;     // 止める (アクセルを離してブレーキ)
//         float speed = drive->speed; // 今の前向きの速さ (m/s)
//     }
#pragma once

#include "RM.h"

#include <string>

namespace rm::vehicles {

RM_SCRIPT(Label="乗り物の操作")
struct VehicleDrive {
    RM_PROPERTY(Edit, Label="入力で動かす", Tooltip="オフ: 入力を読まない (アクセルを離してブレーキ)") bool enabled = true;
    RM_PROPERTY(Edit, Label="乗っている時だけ", Tooltip="オン: 誰かが乗っている間だけ入力で動かす (乗り降り)。オフ: いつも") bool onlyWithDriver = false;
    RM_PROPERTY(Edit, Label="ハンドルを切る速さ (秒)", Tooltip="真ん中からいっぱいまで切るのにかかる時間 (キーでもなめらかに)。0: すぐ", Min=0, Max=5)
    float steerTime = 0.25f;
    RM_PROPERTY(Edit, Label="アクセルのアクション", Tooltip="ゲームの設定の「入力」のアクションの名前。+ で前・- でバック") std::string accelAction = "MoveY";
    RM_PROPERTY(Edit, Label="ハンドルのアクション", Tooltip="+ で右") std::string steerAction = "MoveX";
    RM_PROPERTY(Edit, Label="ブレーキのアクション", Tooltip="空: ブレーキのボタンなし (逆にアクセルを押すとブレーキ)") std::string brakeAction;
    RM_PROPERTY(Edit, Label="ハンドブレーキのアクション", Tooltip="空: なし") std::string handBrakeAction = "Jump";
    // 飛行機 (部品「乗り物」の種類が飛行機のとき。上の 4 つは使わない)
    RM_PROPERTY(Edit, Label="推力のアクション (飛行機)", Tooltip="+ で推力を上げ、- で下げる (押している間)。- は地上のブレーキも") std::string throttleAction = "Throttle";
    RM_PROPERTY(Edit, Label="機首のアクション (飛行機)", Tooltip="+ (W) で機首を下げる (操縦桿を押す)。「上下を逆に」で + で上げる") std::string pitchAction = "MoveY";
    RM_PROPERTY(Edit, Label="上下を逆に (飛行機)", Tooltip="オン: 機首のアクションの + で機首を上げる") bool invertPitch = false;
    RM_PROPERTY(Edit, Label="傾けるアクション (飛行機)", Tooltip="+ で右へ傾ける") std::string rollAction = "MoveX";
    RM_PROPERTY(Edit, Label="向きのアクション (飛行機)", Tooltip="+ で右を向く (地上では前のタイヤのハンドルも)") std::string yawAction = "Yaw";
    RM_PROPERTY(Edit, Label="推力を上げきる時間 (秒)", Tooltip="0 からいっぱいまで押し続ける時間", Min=0.01, Max=60) float throttleTime = 2;

    RM_PROPERTY(Edit, Label="ひっくり返ったら起こす (秒)", Tooltip="横倒しか逆さまで止まったまま、この秒数たつと、向きだけ残して起こし、少し持ち上げる (自転車は人が乗っている時だけ)。0: 起こさない", Min=0, Max=60)
    float uprightAfter = 3;

    RM_TRANSIENT() float steer = 0;   // なめらかにしたハンドル
    RM_TRANSIENT() float speed = 0;   // 今の前向きの速さ (m/s。ほかのスクリプトが読む)
    RM_TRANSIENT() float throttle = 0;  // 飛行機: 今の推力 0..1 (ほかのスクリプトが読む)
    RM_TRANSIENT() bool toldNoVehicle = false;
    RM_TRANSIENT() bool toldMoving = false;
    RM_TRANSIENT() float overTime = 0;  // ひっくり返って止まっている秒数

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
    void Fly(rm::Entity self, float dt);
    bool Driving(rm::Entity self) const;
    void Upright(rm::Entity self, float dt);
};

}  // namespace rm::vehicles
