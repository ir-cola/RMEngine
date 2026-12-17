#include "rm_engine/achievements/runtime/Register.h"

#include "rm_engine/achievements/runtime/AchievementService.h"
#include "rm_engine/achievements/runtime/ScriptAchievements.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::achievements {

void RegisterRuntime(RuntimeRegistry& registry) {
    // 実績 (スクリプトの後に動き、変わった記録をフレームの終わりに書く)。
    static const game_production::PlayServiceInfo kService{kAchievementServiceName, &CreateAchievementService, "実績"};
    registry.Contribute(game_production::kPlayServicePoint, kService);
    // スクリプト: sdk/RMAchievements.h。include していれば、書き出したゲームに入れる。
    registry.Contribute(game_production::kScriptApiPoint, ScriptAchievementsPart());
    static const game_production::ScriptHeaderInfo kHeader{"RMAchievements.h"};
    registry.Contribute(game_production::kScriptHeaderPoint, kHeader);
}

}  // namespace rm::achievements

// 書き出したゲームの生成された main が呼ぶ。
RM_RUNTIME_ENTRY(rm_engine, achievements, rm::achievements::RegisterRuntime)
