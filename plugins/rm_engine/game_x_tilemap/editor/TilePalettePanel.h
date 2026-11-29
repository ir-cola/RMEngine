#pragma once
// ゲーム制作 × タイルマップ (エディター) - パネル「タイルパレット」: 置く物を大きな絵で並べて選ぶ (動くタイル・
// オートタイルの種類・名前を付けたタイル)。選ぶとシーンビューの道具が筆に切り替わる。塗る層は選択中のタイルの層。

#include "rm_engine/game_production/editor/SceneView.h"

#include <memory>

namespace rm::game_x_tilemap {

std::unique_ptr<game_production::SceneView> CreateTilePalettePanel();

}  // namespace rm::game_x_tilemap
