#pragma once
// フォトモード (game_production/runtime/PhotoMode.h) の 3D の見た目: 寄る (画角・平行投影の大きさ) と仕上げ (露出・ピント・色・
// ビネット・フィルター)。入る前のカメラの部品を覚え、毎フレームそれに値を当てて書く。出るときに覚えた部品へ戻す。

#include "rm_engine/game_production/runtime/PhotoMode.h"
#include "rm_engine/game_x_3d/runtime/Finish.h"

namespace rm::game_x_3d {

// `base` (カメラかシーンの仕上げ) に `look` を当てた仕上げ (純粋)。動きのブレは切る (止めた世界でカメラを動かすと全体がブレるため)。
Finish PhotoFinish(const Finish& base, const game_production::PhotoLook& look);
// 寄った画角 (度。1〜179)。
float PhotoFieldOfView(float fieldOfView, float zoom);

const game_production::PhotoSpaceInfo& PhotoSpace3D();

}  // namespace rm::game_x_3d
