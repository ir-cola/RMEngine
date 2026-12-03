#pragma once
// ゲーム制作 × 地形 のエディターの部分: 部品「地形」の見せ方 (「新しい地形を作る」)・追加 ▸ 3D オブジェクト ▸ 地形・
// アセットの種類 .rmterrain (作成 ▸ 地形)・書き出しの焼き手 (Baked/<id>.rmterrain)・「地形」タブ (TerrainTab.h)・
// シーンビューの筆 (TerrainTool.h)。

namespace rm::editor {
class PluginRegistry;
}

namespace rm::game_x_terrain {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::game_x_terrain
