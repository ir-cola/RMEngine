#pragma once
// つなぎ Tween × 2D: Transform 2D の位置・回転・大きさと、スプライトの色を Tween の口に差し出す。
// ID はここに 1 か所だけ書く (と plugin.json に)。

#include "core/PluginId.h"

namespace rm::tween_x_2d {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "tween_x_2d"};

}  // namespace rm::tween_x_2d
