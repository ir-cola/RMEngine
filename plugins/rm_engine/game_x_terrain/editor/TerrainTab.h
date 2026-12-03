#pragma once
// 「地形」タブ (ゲームのソフトのパネル: ゲーム制作の ViewPanelInfo)。設計 docs/TERRAIN.md 6-2 (段階 2 の分)。
//
//   ┌ 地形: Field.rmterrain  (エンティティの名前) ──────────────────────────────┐
//   │ 道具  [上げる][下げる][ならす][平ら][穴]   (押すとシーンビューの左ドラッグがその筆。もう一度で外す) │
//   │ 筆    半径 [ 8 ] m   強さ [====|---] 0.40   縁 [=======|-] 70 %                     │
//   │       平らにする高さ [ 12.5 ] m  (Ctrl + クリックで拾う)                              │
//   │ 大きさ 8 x 8 区画 (512 x 512 m・マス 1 m)                         [区画を足す ▾] │
//   │ 高さの範囲 [ -100 ] 〜 [ 400 ] m  [範囲を変える]                                   │
//   └──────────────────────────────────────────────────────────────┘
//
// タブは選んだエンティティの地形を見る (地形の無いエンティティなら、シーンの最初の地形)。無ければ説明と「地形を作る」。
// 塗るのはシーンビュー (TerrainTool.h)。道具と筆の設定は見え方 (TerrainEdit.h の Editing(): プロジェクトに入れない)。
// 区画を足す・高さの範囲を変える はそれぞれ Undo の 1 件 (TerrainContentCommand。-X / -Z に足すときは、前の地面が
// 同じ場所に残るようにエンティティの位置も動かす: 同じ 1 件)。Play 中は道具も編集も使えない (薄く)。
// 層・木・草の一覧は後の段階 (4・6)。

#include "rm_engine/game_production/editor/SceneView.h"

#include <memory>

namespace rm::game_x_terrain {

std::unique_ptr<game_production::SceneView> CreateTerrainTab();

}  // namespace rm::game_x_terrain
