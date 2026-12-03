#pragma once
// ゲーム制作 × 地形 のランタイム部分 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ):
// 部品「地形」(TerrainRenderer.h) と、地形を描く処理 (TerrainDraw.h: ゲーム制作 × 3D の口 world_meshes)・地面の高さ
// (TerrainGround.h: ゲーム制作 × 3D の口 ground)・スクリプトの RMTerrain.h (ScriptTerrain.h)。

#include "core/RuntimeRegistry.h"

namespace rm::game_x_terrain {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::game_x_terrain
