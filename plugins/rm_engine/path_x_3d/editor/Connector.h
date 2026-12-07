#pragma once
// 道 × 3D のエディターの部分 (docs/PATH.md 6 章): 3D のシーンビューに、選んでいる道の線と点を出し、点をドラッグで動かす
// (ゲーム制作 × 3D の口 scene_tool。点の上でだけ左ボタンを取る: SceneTool::Watch)。Ctrl + クリックで線の上に点を足す。

namespace rm::editor {
class PluginRegistry;
}

namespace rm::path_x_3d {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::path_x_3d
