// 見本のスクリプト: スライダーの関節の台を、モーターで「下」と「上」の間で行き来させる (rm::Joint::Position と SetMotorSpeed)。
// A sample script: moves a platform on a slider joint back and forth between "下" (bottom) and "上" (top) with its motor
// (rm::Joint::Position and SetMotorSpeed).
#pragma once

#include "RM.h"

RM_SCRIPT(Label="台を行き来させる")
struct SliderBackAndForth {
    RM_PROPERTY(Edit, Label="速さ", Tooltip="1 秒に動く長さ", Min=0) float speed = 1;
    RM_PROPERTY(Edit, Label="下", Tooltip="ここまで下りたら上へ (Play の始めの所が 0)") float bottom = 0.1f;
    RM_PROPERTY(Edit, Label="上", Tooltip="ここまで上がったら下へ") float top = 2.4f;
    RM_TRANSIENT() bool down = false;

    void BeginPlay(rm::Entity self);
    void Tick(rm::Entity self, float dt);
};
