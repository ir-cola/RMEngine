#pragma once
// スクリプト API の物理の部分 (sdk/RMPhysics.h): 力、速さ、レイ、キャラクター。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::physics {

const game_production::ScriptApiPart& ScriptPhysicsPart();
const game_production::ScriptApiPart& ScriptPhysicsPart2();  // 版 2 (自分を除くレイ・球・跳ばす …)
const game_production::ScriptApiPart& ScriptPhysicsPart3();  // 版 3 (関節: rm::Joint)
const game_production::ScriptApiPart& ScriptPhysicsPart4();  // 版 4 (下に降りる: rm::Physics::DropThrough)
const game_production::ScriptApiPart& ScriptPhysicsPart5();  // 版 5 (回る・重なり・眠る・重力・MoveTo)
const game_production::ScriptApiPart& ScriptPhysicsPart6();  // 版 6 (キャラクターの大きさ・縦の速さ)
const game_production::ScriptApiPart& ScriptPhysicsPart7();  // 版 7 (重力の場: GravityAt・キャラクターの上・場の入り切り)
const game_production::ScriptApiPart& ScriptPhysicsPart8();  // 版 8 (材質つきのレイ: RayHit::material / materialName)
const game_production::ScriptApiPart& ScriptPhysicsPart9();  // 版 9 (2D の重力の場: GravityAt2D)
const game_production::ScriptApiPart& ScriptPhysicsPart10();  // 版 10 (当たるレイヤーを選ぶ: Mask)

}  // namespace rm::physics
