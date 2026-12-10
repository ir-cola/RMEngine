#pragma once
// ゲーム制作 × タイルマップ - Tiled / LDtk のマップを、RM のタイルマップの Prefab にする (docs/TILEMAP.md 24 章)。
//
//   アセットのパネルで .tmx / .tmj / .ldtk を右クリック ▸「タイルマップに変換」:
//     <マップ>.rmtileset   マップのタイルセットを全部、絵の元として (画像はマップが指す Assets の中のもの)
//     <マップ>.rmprefab    タイルマップ (グリッド ─ 層 …・オブジェクトの層 ─ オブジェクト …)。シーンへドラッグで置く
//     <マップ>_intgrid.png LDtk の IntGrid の色の四角 (IntGrid があるときだけ)
//   もう一度変換すると、同じ名前のファイルを書き直す (ID は変わらない: 置いた Prefab は「読み直す」で追いかける)。

#include "base/Json.h"
#include "base/Ref.h"
#include "rm_engine/tilemap/editor/MapImport.h"

#include <string>

namespace rm::editor {
struct AssetActionContext;
}

namespace rm::game_x_tilemap {

// 取り込んだマップ → Prefab のファイルの中身 (純粋。tests/TestTilemapImport.cpp)。一番上は `name` という名前の
// エンティティ: グリッドが 1 つならそれ自身がグリッド、いくつもあれば (LDtk のレベル) その子にグリッドを並べる。
// 層の並び順は奥から 0・10・20 …。`previous`: 前の Prefab (知らないキーを残す)。
json::Value ImportedPrefab(const tilemap::ImportedMap& map, const AssetRef& tileset, const std::string& name, const json::Value* previous = nullptr);

// アセットのパネルの右クリック「タイルマップに変換」。
void ConvertMapAsset(const editor::AssetActionContext& context);

}  // namespace rm::game_x_tilemap
