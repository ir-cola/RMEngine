#pragma once
// 地形 × 物理 (つなぎ) のランタイム部分 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で
// 呼ぶ): シーンの有効な部品「地形」の区画ごとの高さの格子 (TerrainShapes.h) を、物理の口 rm_engine.physics.static_shapes
// に渡す。区画 1 つ = 動かない物体 1 つ (Jolt の HeightFieldShape)。当たった相手は地形のエンティティ。

#include "core/RuntimeRegistry.h"

namespace rm::terrain_x_physics {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::terrain_x_physics
