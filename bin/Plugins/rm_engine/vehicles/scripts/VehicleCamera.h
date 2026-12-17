// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 乗り物)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 乗り物のカメラ: ゲームのカメラ (部品「カメラ」のある物) に付ける。乗り物の後ろ上から、乗り物を見て追う。
// 車とバイクは水平の向きだけ追い (坂や傾きで揺れない)、飛行機は機体の向きと傾きごと追う。
// 壁や台があれば、その手前に寄る (乗り物からカメラへ物理の球を投げる。2026-12-17、版 0.0.200)。
// 「乗り降り」が乗った時に追う物を入れて、このカメラをゲームのカメラにする。
#pragma once

#include "RM.h"

namespace rm::vehicles {

RM_SCRIPT(Label="乗り物のカメラ")
struct VehicleCamera {
    RM_PROPERTY(Edit, Label="追う乗り物", Tooltip="空: 「乗り降り」が乗った乗り物を入れる (それまでは自分の親)") rm::EntityRef target;
    RM_PROPERTY(Edit, Label="距離 (m)", Tooltip="乗り物の後ろへ", Min=0, Max=1000) float distance = 7.0f;
    RM_PROPERTY(Edit, Label="高さ (m)", Tooltip="乗り物の中心から上へ", Min=-100, Max=100) float height = 2.5f;
    RM_PROPERTY(Edit, Label="見る高さ (m)", Tooltip="乗り物の中心からこれだけ上を見る", Min=-100, Max=100) float lookHeight = 1.0f;
    RM_PROPERTY(Edit, Label="なめらかさ (秒)", Tooltip="追う遅れ。0: ぴったり", Min=0, Max=5) float smoothing = 0.15f;
    RM_PROPERTY(Edit, Label="壁に埋まらない", Tooltip="乗り物の見る点からカメラへ球を投げ、当たったらその手前に寄る (物理が要る)") bool avoidWalls = true;

    RM_TRANSIENT() RmEntityId following = 0;  // 今追っている物 (変わったら、すぐその後ろへ)
    RM_TRANSIENT() rm::Vec3 back{0, 0, -1};    // なめらかにした後ろの向き (ワールド)
    RM_TRANSIENT() rm::Vec3 up{0, 1, 0};       // なめらかにした上の向き

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::vehicles
