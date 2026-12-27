#pragma once
// ゲーム制作 x 3D - マテリアル (.rmmat) のプレビュー (editor/assets/AssetView.h): そのマテリアルを塗った球を、
// マウスで回して見る。インスペクターで変えている途中の値 (まだファイルに書いていない) もそのまま出る。

#include "editor/plugin/Software.h"

namespace rm::game_x_3d {

void RegisterMaterialView(editor::PluginRegistry& registry);

}  // namespace rm::game_x_3d
