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
    RM_PROPERTY(Edit, Label="ハンドルを切る速さ (秒)", Tooltip="真ん中からいっぱいまで切るのにかかる時間 (キーでもなめらかに)。0: すぐ", Min=0, Max=5)
    float steerTime = 0.25f;
    RM_PROPERTY(Edit, Label="アクセルのアクション", Tooltip="ゲームの設定の「入力」のアクションの名前。+ で前・- でバック") std::string accelAction = "MoveY";
    RM_PROPERTY(Edit, Label="ハンドルのアクション", Tooltip="+ で右") std::string steerAction = "MoveX";
    RM_PROPERTY(Edit, Label="ブレーキのアクション", Tooltip="空: ブレーキのボタンなし (逆にアクセルを押すとブレーキ)") std::string brakeAction;
    RM_PROPERTY(Edit, Label="ハンドブレーキのアクション", Tooltip="空: なし") std::string handBrakeAction = "Jump";

    RM_TRANSIENT() float steer = 0;   // なめらかにしたハンドル
    RM_TRANSIENT() float speed = 0;   // 今の前向きの速さ (m/s。ほかのスクリプトが読む)
    RM_TRANSIENT() bool toldNoVehicle = false;
    RM_TRANSIENT() bool toldMoving = false;

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::vehicles
