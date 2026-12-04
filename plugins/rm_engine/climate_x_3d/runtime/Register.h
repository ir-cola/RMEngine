#pragma once
// 気候 × 3D (つなぎ) のランタイム部分 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ):
// 気候の口 rm_engine.climate.ground (気候の地図の点の地面の高さ: 気候のタブが気温を地面の高さで見せる) に、ゲーム制作 × 3D の
// 口 rm_engine.game_x_3d.ground (地形) の答えを渡す。docs/TERRAIN.md 段階 7。

#include "core/RuntimeRegistry.h"

namespace rm::climate_x_3d {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::climate_x_3d
