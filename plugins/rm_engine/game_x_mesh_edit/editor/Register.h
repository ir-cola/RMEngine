#pragma once
// ゲーム制作 × 形の加工 のエディター部分 (設計 docs/SLICE.md 4-b・5 章):
//   - 部品「刃」の面を、シーンビュー (3D) に線で描く (刃の線を奥行きの幅で伸ばした四角と、表の向きの矢印)
//   - 部品「刃」の「試し斬り」→「斬る」: 刃の面に入るメッシュの物を斬る (Play していなくても)。かけらは
//     Assets/Sliced/ の .glb に書き、メッシュの部品のモデルをそれにする。1 つの Undo (書いたファイルは残す)
//   - 部品「斬れる」の「試し斬り」→「刃を置く」: その物を斬る刃の物を作る
// 部品・スクリプト向けの部分・Play の中の斬るはランタイム部分 (runtime/)。

#include "editor/plugin/Software.h"

namespace rm::game_x_mesh_edit {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::game_x_mesh_edit
