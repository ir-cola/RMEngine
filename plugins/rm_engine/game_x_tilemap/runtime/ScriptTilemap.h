#pragma once
// スクリプト API のタイルマップの部分 (sdk/RMTilemap.h): Play のシーンのタイルの層を読み書きする。
// RegisterRuntime が ゲーム制作 の kScriptApiPoint に出す。tests/TestTilemap.cpp。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::game_x_tilemap {

const game_production::ScriptApiPart& ScriptTilemapPart();

}  // namespace rm::game_x_tilemap
