// 見本のスクリプト: 押しっぱなし ↔ 切り替えを確かめる。アクション「走る」(Run: Shift・左スティックの押し込み) を
// 押している扱いかを「文字 (UI)」に出す。設定の「走るを切り替えに」をオンにすると、押すたびにオン / オフになる。
// このスクリプトは文字 (UI) のエンティティに付けます。
// A sample script to try hold / toggle: shows on a Text (UI) whether the "Run" action (Shift, left stick press) counts
// as held. With "Toggle run" on in the settings, each press switches it on or off. Put it on a Text (UI) entity.
#pragma once

#include "RM.h"

RM_SCRIPT(Label="走るの状態を出す")
struct RunState {
    RM_TRANSIENT() int shown = -1;

    void Tick(rm::Entity self, float dt);
};
