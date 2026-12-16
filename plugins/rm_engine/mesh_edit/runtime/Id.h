#pragma once
// プラグイン 形の加工 の ID - ここに 1 度だけ書く (plugin.json にも書き、起動時に突き合わせる)。
// 形 (MeshData) を加工する純粋な計算: 刃で斬る・切り口のふた (Slice.h)・穴のある多角形の三角形分割 (Polygon.h)。
// ゲームで斬るのはつなぎ ゲーム制作 × 形の加工 (game_x_mesh_edit)。後でモデリングのソフトのナイフ・二等分も使う (docs/SLICE.md)。

#include "core/PluginId.h"

namespace rm::mesh_edit {

inline constexpr PluginIdLiteral kPluginId{"rm_engine", "mesh_edit"};

}  // namespace rm::mesh_edit
