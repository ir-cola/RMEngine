#pragma once
// 道 × 2D のエディターの部分 (docs/PATH.md 6 章): 2D のシーンビューに、選んでいる道の線と点を出し、点をドラッグで動かす
// (ゲーム制作 × 2D の口 scene_tool の、選ばなくても働く道具: SceneTool2D::Watch)。Ctrl + クリックで線の上に点を足す。

namespace rm::editor {
class PluginRegistry;
}

namespace rm::path_x_2d {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::path_x_2d
