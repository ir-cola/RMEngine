// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン 道)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
//
// 道のイベントを出す: この物に届いたイベント (部品「道に沿って動く」の点のイベントなど) をコンソールに出す。
// 道の点にイベントの名前を書いたら、動く物にこれを付けて、いつ届くかを確かめる (見本「見回りと周回の見本 (3D)」の敵)。
//
//   自分のスクリプトでは OnEvent で受け取る:
//     void OnEvent(rm::Entity self, const rm::Event& e) {
//         if (e.Is("LookAround")) { ... }   // e.number: 点の番号 (0 から)、e.entity: 道の物
//     }
#pragma once

#include "RM.h"

namespace rm::path {

RM_SCRIPT(Label="道のイベントを出す")
struct PathEventLog {
    RM_PROPERTY(Edit, Label="コンソールに出す", Tooltip="オフ: 出さない") bool enabled = true;

    void OnEvent(rm::Entity self, const rm::Event& e);
};

}  // namespace rm::path
