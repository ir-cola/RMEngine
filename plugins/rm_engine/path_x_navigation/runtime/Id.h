#pragma once
// つなぎ 道 × ナビ (docs/NAVIGATION.md 18-4): 道に沿って動く床に、横から見るナビの動く者を乗せる。
// ID はここに 1 か所だけ書く (と plugin.json に)。

#include "core/PluginId.h"

namespace rm::path_x_navigation {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "path_x_navigation"};

}  // namespace rm::path_x_navigation
