#pragma once
// スクリプト API の地形の部分 (sdk/RMTerrain.h): Play のシーンの地形の地面の高さと向きと層 (TerrainGround.h と同じ答え)。
// RegisterRuntime が ゲーム制作 の kScriptApiPoint に出す。tests/TestTerrainPhysics.cpp。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::game_x_terrain {

const game_production::ScriptApiPart& ScriptTerrainPart();
// 版 1 (層の無い前の SDK で作ったスクリプト): 同じ表の頭。
const game_production::ScriptApiPart& ScriptTerrainPartVersion1();

}  // namespace rm::game_x_terrain
