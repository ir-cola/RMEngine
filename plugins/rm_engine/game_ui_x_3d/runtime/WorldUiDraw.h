#pragma once
// ゲーム UI × 3D - 3D の世界に置く UI を描く (ゲーム制作 × 3D の WorldDrawer: シーンビュー・ゲームビュー・書き出したゲーム)。
//
//   1. 板の絵   3D の世界のキャンバスを全部、1 枚の大きな絵 (アトラス。2048 / 4096 四方) に並べ、画面の UI と同じ
//               UiRenderer (Direct2D) で描く。キャンバスごとにその四角で切る。描いた後、縮めた絵 (ミップマップ) を作る
//   2. 板       仕上げ (トーンマップ) の後に、画面の色のまま四角い板として描く (RenderFrame::overlays)。板の形は
//               PlaceBoard (WorldUi.h: マウスと同じ式)。隠れ方ごとに深度テストを変える: 物の後ろに隠れる = 手前の物が
//               あれば描かない / 隠れた部分を薄く出す = それに加えて隠れた所を薄く (同じ板をもう一度、奥のときだけ) /
//               いつも一番手前 = 深度を見ない。透けるので奥から手前の順に
//   3. 深度     ゲームの絵 (エディターのゲームビュー・書き出したゲーム) では、マウスの所の場面の深度を 1 点だけ GPU から
//               読み戻す (数フレーム遅れ: 待たない)。マウスが「隠れた板」を押さないため (WorldUi.h の PointerDepth)

#include "rm_engine/game_x_3d/runtime/WorldDraw.h"

#include <memory>

namespace rm::game_ui_x_3d {

std::unique_ptr<game_x_3d::WorldDrawer> CreateWorldUiDraw();
// 世界に描く物の口 (game_x_3d::kWorldDrawPoint) に差し出す物。エディターは RegisterEditor で、書き出したゲームは
// このファイルの RM_RUNTIME_ENTRY で足す (テストの一覧は描画を持たない: Register.cpp は描く物を知らない)。
const game_x_3d::WorldDrawInfo& WorldDrawPart();

}  // namespace rm::game_ui_x_3d
