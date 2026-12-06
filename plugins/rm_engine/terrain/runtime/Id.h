#pragma once
// 地形プラグインの ID - ここに 1 回だけ書く (plugin.json にも書き、起動時に比べる)。

#include "core/PluginId.h"

namespace rm::terrain {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "terrain"};

}  // namespace rm::terrain
