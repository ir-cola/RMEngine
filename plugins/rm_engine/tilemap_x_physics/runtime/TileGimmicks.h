#pragma once
// タイルマップ × 物理 - 仕掛けのタイル (タイルの情報の「仕掛け」: tilemap/runtime/Tileset.h)。
//
//   壊せる            叩く向きから「叩く速さ」より速くぶつかると、そのマスが空になる
//   叩くと中身が出る  同じくぶつかると、中身の Prefab をマスの上に作り、そのマスは「叩いた後のタイル」になる
//   ばね              上に乗った物を「跳ばす速さ」で跳ばす (キャラクターは跳ぶ)
//   ベルトコンベアー  上の物を運ぶ (物理の形の表面の速さ: TileColliders が渡す。ここではすることが無い)
//
// 働いたら層のエンティティに、スクリプトのイベント TileBroken / TileOpened / TileSpring を送る
// (text = "x,y"、entity = ぶつかった物)。物理の刻みのすぐ後の固定の刻みのシステム。tests/TestTilemap.cpp。

#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/tilemap_x_physics/runtime/TileColliders.h"

namespace rm::tilemap_x_physics {

// アセットの中身 (書き出したゲーム: .rmpak のバイト / エディターの Play: プロジェクトのファイル)。
AssetBytes BytesFrom(const game_production::AssetAccess* assets);

void RunTileGimmicks(game_production::SystemContext& ctx);

}  // namespace rm::tilemap_x_physics
