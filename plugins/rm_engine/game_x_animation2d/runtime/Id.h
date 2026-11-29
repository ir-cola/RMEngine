#pragma once
// コネクター ゲーム制作 × 2D アニメーション の ID - ここに 1 か所だけ書く (と plugin.json に。起動時に突き合わせる)。

#include "core/PluginId.h"

namespace rm::game_x_animation2d {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "game_x_animation2d"};

}  // namespace rm::game_x_animation2d
