#pragma once
// プラグイン ゲームの AI の ID - ここに 1 度だけ書く (と plugin.json にも。起動時に比べる)。

#include "core/PluginId.h"

namespace rm::game_ai {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "game_ai"};

}  // namespace rm::game_ai
