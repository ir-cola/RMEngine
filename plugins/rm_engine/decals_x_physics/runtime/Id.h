#pragma once
// つなぎ デカール × 物理 の ID - ここに 1 度だけ書く (plugin.json にも書き、起動時に突き合わせる)。
// テンプレートのスクリプト「弾の跡を撃つ」(rm::Physics::Raycast で当たった面に rm::Decals::Stamp) と、その見本のテンプレート。

#include "core/PluginId.h"

namespace rm::decals_x_physics {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "decals_x_physics"};

}  // namespace rm::decals_x_physics
