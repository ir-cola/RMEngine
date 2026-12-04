#pragma once
// 地形 × ナビ (つなぎ) の ID - ここに 1 回だけ書く (plugin.json にも書き、起動時に比べる)。

#include "core/PluginId.h"

namespace rm::terrain_x_navigation {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "terrain_x_navigation"};

}  // namespace rm::terrain_x_navigation
