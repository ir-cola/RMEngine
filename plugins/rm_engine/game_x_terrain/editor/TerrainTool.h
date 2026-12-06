#pragma once
// ゲーム制作 × 地形 (エディター) - シーンビューの地形の筆 (ゲーム制作 × 3D の口 scene_tool: SceneTool.h。docs/TERRAIN.md 6-3)。
// 「地形」タブで道具 (上げる・下げる・ならす・平ら・穴) を選んでいる間、3D のシーンビューの左ボタンはこの筆:
//
//   マウスの下  地形 (TerrainEdit.h の FindTarget) に光線を当て (terrain::Raycast: 描く三角形と同じ。物理は使わない)、
//               筆の輪 (半径の円と、強さの分だけ内側の円: theme::SceneBrush) を地面に沿って描く
//   左ドラッグ  判子を押す (terrain::StrokePath / ApplyStamp)。Shift: 反対 (下げる・上げる・穴をふさぐ)。
//               平ら: Ctrl + クリックでその所の高さを拾う (タブの「平らにする高さ」に)
//   離す        Undo の 1 件 (触った区画だけの前と後: TerrainStrokeCommand) を積み、アセットに書く
//   Esc         押している途中ならその筆をやめる (始めに戻す・何も積まない)。押していなければ道具をやめる
//   履歴が動く  筆の途中で Ctrl+Z などがあったら、その筆をやめる (自分が書いた区画だけ戻す。何も積まない)
// 区画のメッシュの作り直しは描く側 (runtime/TerrainDraw.h: 1 フレーム 2 ms まで)。Play 中は使わない。

#include "rm_engine/game_x_3d/editor/SceneTool.h"

#include <memory>

namespace rm::game_x_terrain {

std::unique_ptr<game_x_3d::SceneTool> CreateTerrainTool();

}  // namespace rm::game_x_terrain
