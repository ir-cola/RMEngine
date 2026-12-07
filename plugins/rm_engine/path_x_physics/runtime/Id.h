#pragma once
// つなぎ 道 × 物理 (docs/PATH.md 4 章): 道で動かす間だけ剛体をキネマティックにする (段階 ② で動く床に乗せる)。
// ID はここに 1 か所だけ書く (と plugin.json に)。

#include "core/PluginId.h"

namespace rm::path_x_physics {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "path_x_physics"};

}  // namespace rm::path_x_physics
