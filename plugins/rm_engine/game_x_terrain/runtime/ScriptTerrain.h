#pragma once
// スクリプト API の地形の部分 (sdk/RMTerrain.h): Play のシーンの地形の地面の高さと向き (TerrainGround.h と同じ答え)。
// RegisterRuntime が ゲーム制作 の kScriptApiPoint に出す。tests/TestTerrainPhysics.cpp。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::game_x_terrain {

const game_production::ScriptApiPart& ScriptTerrainPart();

}  // namespace rm::game_x_terrain
