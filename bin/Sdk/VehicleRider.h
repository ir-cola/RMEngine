// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 乗り物)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 乗り降り: 乗る人 (プレイヤー) に付ける。アクションを押すと、近くの空いた乗り物に乗り、乗っている間に押すと降りる
// (rm::Vehicle::Board / Leave)。乗っている間は「乗り物のカメラ」をゲームのカメラにし、降りると前のカメラに戻す。
//
// 乗ると、乗り物が乗る人の体の部品 (物理のキャラクターなど) を外し、スクリプトの enabled (簡易移動の「入力で動かす」
// など) をオフにする。降りると戻す。このスクリプトには enabled が無いので、乗っている間も動く。
#pragma once

#include "RM.h"

#include <string>

namespace rm::vehicles {

RM_SCRIPT(Label="乗り降り")
struct VehicleRider {
    RM_PROPERTY(Edit, Label="乗り降りのアクション", Tooltip="ゲームの設定の「入力」のアクションの名前") std::string action = "Interact";
    RM_PROPERTY(Edit, Label="乗れる距離 (m)", Tooltip="乗り物の中心までこれより近いと乗れる", Min=0.1, Max=100) float reach = 3.5f;
    RM_PROPERTY(Edit, Label="乗り物のカメラ", Tooltip="乗っている間のゲームのカメラ (部品「カメラ」と「乗り物のカメラ」の付いた物)。空: カメラを替えない")
    rm::EntityRef camera;

    RM_TRANSIENT() RmEntityId riding = 0;        // 乗っている乗り物 (ほかのスクリプトが読む)
    RM_TRANSIENT() RmEntityId cameraBefore = 0;  // 乗る前のゲームのカメラ

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};

}  // namespace rm::vehicles
