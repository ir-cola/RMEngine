#pragma once
// つなぎ ゲーム制作 × 形の加工 の ID - ここに 1 度だけ書く (plugin.json にも書き、起動時に突き合わせる)。
// ゲームの物を斬って 2 つの物にする (部品「斬れる」「刃」・rm::Slice。設計 docs/SLICE.md)。

#include "core/PluginId.h"

namespace rm::game_x_mesh_edit {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "game_x_mesh_edit"};

}  // namespace rm::game_x_mesh_edit
