// 見本のスクリプト: ← → で歩き、Jump (Space) で跳び、Fire で足元のタイルを掘る。
// A sample script: Left / Right walk, Jump (Space) jumps, and Fire digs the tile under your feet.
#pragma once

#include "RM.h"

RM_SCRIPT(Label="2D の主人公")
struct Hero2D {
    RM_PROPERTY(Edit, Label="歩く速さ", Min=0) float speed = 5.0f;
    RM_PROPERTY(Edit, Label="跳ぶ速さ", Min=0) float jump = 8.5f;

    void Tick(rm::Entity self, float dt);
};
