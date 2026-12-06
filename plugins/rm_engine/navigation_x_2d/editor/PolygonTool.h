#pragma once
// ナビ × 2D - 2D のシーンビューの道具「多角形の点」(口 rm_engine.game_x_2d.scene_tool)。選んだ「ナビのエリア」
// (2D) の点を動かす・辺をクリックして足す・Shift+クリックで消す (3 点は残す)。形が長方形や円なら、最初の
// クリックで多角形にする。1 回のドラッグ (足す・消すも) = Undo の 1 件 (憲法 7)。

#include "rm_engine/game_x_2d/editor/SceneTool2D.h"

#include <memory>

namespace rm::navigation_x_2d {

std::unique_ptr<game_x_2d::SceneTool2D> CreatePolygonTool();

}  // namespace rm::navigation_x_2d
