#pragma once
// ゲーム UI × 3D プラグインの ID - ここに 1 回だけ書く (plugin.json にも書き、起動時に比べる)。

#include "core/PluginId.h"

namespace rm::game_ui_x_3d {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "game_ui_x_3d"};

}  // namespace rm::game_ui_x_3d
