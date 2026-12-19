// 見本のスクリプト: AI (部品「AI」) の状態が変わったときと、状態の動き「攻撃」の合図を、コンソールに出す。
// ダメージや弾は、ここ (OnEvent の "AIAttack") で作る。
// A sample script: logs the AI's state changes and the "Attack" action's signals. Make damage or bullets here
// (OnEvent "AIAttack").
#pragma once

#include "RM.h"

RM_SCRIPT(Label="攻撃の合図をコンソールに")
struct AttackLog {
    RM_TRANSIENT() int count = 0;

    void OnEvent(rm::Entity self, const rm::Event& e);
};
