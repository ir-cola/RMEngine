#pragma once
// 地形 × ナビ (つなぎ) のランタイム部分 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ):
// ナビの口 rm_engine.game_x_navigation.source に「地形」(id "terrain": 部品「ナビメッシュ」の「地形を焼く」) を差し出す。
// 地形の三角形 (穴を抜く・層のエリア) と、当たりのある木の幹。docs/TERRAIN.md 5-7・段階 8。

#include "core/RuntimeRegistry.h"

namespace rm::terrain_x_navigation {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::terrain_x_navigation
