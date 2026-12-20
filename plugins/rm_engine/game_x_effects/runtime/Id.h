#pragma once
// コネクター ゲーム制作 × エフェクト の ID - ここに 1 か所だけ書く (と plugin.json に。起動時に突き合わせる)。設計 docs/EFFECTS.md。

#include "core/PluginId.h"

namespace rm::game_x_effects {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "game_x_effects"};

}  // namespace rm::game_x_effects
