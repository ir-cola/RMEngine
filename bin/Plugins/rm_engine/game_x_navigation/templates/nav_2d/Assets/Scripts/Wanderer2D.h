// 見本のスクリプト: 歩ける所のでたらめな点へ、着くたびに歩き直す。
// A sample script: wander to random walkable points.
#pragma once

#include "RM.h"

RM_SCRIPT(Label="うろうろ歩く (2D)")
struct Wanderer2D {
    RM_PROPERTY(Edit, Label="行ける範囲", Min=1) float radius = 8;
    RM_TRANSIENT() float timer = 0;

    void Tick(rm::Entity self, float dt);
    void OnEvent(rm::Entity self, const rm::Event& e);
};
