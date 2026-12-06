#pragma once
// タイルマップ × ナビ (つなぎ) の ID - ここに 1 回だけ書く (plugin.json にも書き、起動時に比べる)。

#include "core/PluginId.h"

namespace rm::tilemap_x_navigation {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "tilemap_x_navigation"};

}  // namespace rm::tilemap_x_navigation
