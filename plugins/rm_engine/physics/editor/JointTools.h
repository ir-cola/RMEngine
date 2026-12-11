#pragma once
// 物理 のエディターの部分 - 関節 (docs/PHYSICS_JOINTS.md 4 章):
//   シーンビュー (3D と 2D): 選んでいる物の関節の、つなぐ点の印・相手への線・軸・角度の制限の扇・玉の円すい・
//     スライダーの範囲・ばねのジグザグ。つなぐ点とばねの相手の点は、印の上でドラッグして動かす (道の点と同じ
//     「印の上でだけ働く道具」: game_x_3d::SceneTool::Watch / game_x_2d::SceneTool2D::Watch。Undo 1 回)
//   インスペクター: 部品「関節」それぞれの下に「今の位置から決める」(JointPanel.cpp。Undo 1 回)
// 計算は JointEdit.h (純粋)。

namespace rm::editor {
class PluginRegistry;
}

namespace rm::physics {

void RegisterJointEditor(editor::PluginRegistry& registry);  // (シーンビューの道具。下の段も足す)
void RegisterJointPanel(editor::PluginRegistry& registry);   // (インスペクターの段: JointPanel.cpp)

}  // namespace rm::physics
