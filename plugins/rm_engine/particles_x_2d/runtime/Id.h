#pragma once
// つなぎ パーティクル × 2D の ID - ここに 1 度だけ書く (plugin.json にも書き、起動時に突き合わせる)。

#include "core/PluginId.h"

namespace rm::particles_x_2d {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "particles_x_2d"};

}  // namespace rm::particles_x_2d
