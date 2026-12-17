// 見本のスクリプト: 矢印 / WASD で歩く。歩いた先はナビメッシュの上に寄せる (壁に入らない)。
// A sample script: walk with the arrow keys / WASD, snapped to the navmesh (never into walls).
#pragma once

#include "RM.h"

RM_SCRIPT(Label="矢印で歩く (2D)")
struct PlayerMove2D {
    RM_PROPERTY(Edit, Label="速さ", Min=0) float speed = 4;

    void Tick(rm::Entity self, float dt);
};
