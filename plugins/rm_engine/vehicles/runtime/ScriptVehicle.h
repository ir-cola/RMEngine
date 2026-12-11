#pragma once
// スクリプトの API の乗り物の部分 (sdk/RMVehicle.h / RMVehicleAbi.h): rm::Vehicle::SetInput などで、部品「乗り物」の
// 運転の値を書き、今の様子を読む。ゲーム制作の kScriptApiPoint で提供する (物理の表とは別の表)。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::vehicles {

const game_production::ScriptApiPart& ScriptVehiclePart();

}  // namespace rm::vehicles
