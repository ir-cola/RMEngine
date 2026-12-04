#pragma once
// 気候 × 3D (つなぎ) の ID - ここに 1 回だけ書く (plugin.json にも書き、起動時に比べる)。

#include "core/PluginId.h"

namespace rm::climate_x_3d {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "climate_x_3d"};

}  // namespace rm::climate_x_3d
