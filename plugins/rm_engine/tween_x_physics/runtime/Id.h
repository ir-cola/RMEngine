#pragma once
// つなぎ Tween × 物理: 位置・回転を Tween で動かす間だけ剛体をキネマティックにする (キャラクターは動かさない)。
// ID はここに 1 か所だけ書く (と plugin.json に)。

#include "core/PluginId.h"

namespace rm::tween_x_physics {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "tween_x_physics"};

}  // namespace rm::tween_x_physics
