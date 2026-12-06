#pragma once
// ゲーム制作 × 地形 (つなぎ) の ID - ここに 1 回だけ書く (plugin.json にも書き、起動時に比べる)。

#include "core/PluginId.h"

namespace rm::game_x_terrain {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "game_x_terrain"};

}  // namespace rm::game_x_terrain
