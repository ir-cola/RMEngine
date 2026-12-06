#pragma once
// ナビ × 2D (つなぎ) の ID - ここに 1 回だけ書く (plugin.json にも書き、起動時に比べる)。

#include "core/PluginId.h"

namespace rm::navigation_x_2d {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "navigation_x_2d"};

}  // namespace rm::navigation_x_2d
