#pragma once
// ゲーム UI × 3D のランタイムの部分 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームにも入る):
//   部品「3D の世界に置く」(WorldUi.h)・ゲーム UI に「このキャンバスは 3D の世界に置く」と言う口 (game_ui::kUiPlacePoint:
//   画面に描かない・マウスを板の上の点に直す)。板を描く物 (WorldUiDraw.h) は別に足す。

#include "core/RuntimeRegistry.h"

namespace rm::game_ui_x_3d {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::game_ui_x_3d
