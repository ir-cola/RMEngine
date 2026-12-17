#pragma once
// スクリプトの部分 rm_engine.achievements.achievements (sdk/RMAchievements.h・RMAchievementsAbi.h)。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::achievements {

const game_production::ScriptApiPart& ScriptAchievementsPart();

}  // namespace rm::achievements
