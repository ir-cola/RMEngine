#pragma once
// ナビ × 2D (つなぎ。エディターだけ): 2D のシーンビューに焼いたナビメッシュ 2D の面を塗る (口
// rm_engine.game_x_2d.scene_fill)・多角形の点の道具 (PolygonTool.h)・追加 ▸ ナビ の 2D の項目。
// (ゲームの中の 2D のナビは game_x_navigation のランタイムがする。)

namespace rm::editor {
class PluginRegistry;
}

namespace rm::navigation_x_2d {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::navigation_x_2d
