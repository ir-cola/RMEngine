#pragma once
// スクリプト API の地形の部分 (sdk/RMTerrain.h): Play のシーンの地形の地面の高さと向きと層 (TerrainGround.h と同じ答え)、
// 地形を変える (段階 10。Play の間だけ: PlayTerrainEdits が止めたときに戻す)。
// RegisterRuntime が ゲーム制作 の kScriptApiPoint に出す。tests/TestTerrainPhysics.cpp。

#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <memory>

namespace rm::game_x_terrain {

const game_production::ScriptApiPart& ScriptTerrainPart();
// 版 1 (層の無い前の SDK で作ったスクリプト)・版 2 (地形を変えられない前の SDK)・版 3 (草の距離の無い前の SDK): 同じ表の頭。
const game_production::ScriptApiPart& ScriptTerrainPartVersion1();
const game_production::ScriptApiPart& ScriptTerrainPartVersion2();
const game_production::ScriptApiPart& ScriptTerrainPartVersion3();
// Play の間だけ生きるサービス: 消える (Play を止める)・シーンを切り替えたとき、スクリプトが変えた地形を元に戻す。
std::unique_ptr<game_production::PlayService> CreatePlayTerrainEdits(const game_production::PlayHost& host);

}  // namespace rm::game_x_terrain
