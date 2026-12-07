#pragma once
// つなぎ Tween × 3D: Transform (3D) の位置・回転・大きさと、メッシュ (3D モデル) の色を Tween の口に差し出す。
// ID はここに 1 か所だけ書く (と plugin.json に)。

#include "core/PluginId.h"

namespace rm::tween_x_3d {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "tween_x_3d"};

}  // namespace rm::tween_x_3d
