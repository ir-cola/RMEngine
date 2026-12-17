#include "rm_engine/game_ai/runtime/Register.h"

#include "rm_engine/game_ai/runtime/AiWorld.h"
#include "rm_engine/game_ai/runtime/Components.h"
#include "rm_engine/game_ai/runtime/ScriptAi.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::game_ai {

void RegisterRuntime(RuntimeRegistry& registry) {
    // 部品: 3D の物にも 2D の物にも (docs/GAME_AI.md 3 章)。
    static const game_production::ComponentInfo kSenses{.type = &reflect::TypeOf<AiSenses>, .folder = "AI"};
    registry.Contribute(game_production::kComponentPoint, kSenses);
    // システム「AI」(固定の刻み・ナビ (-10) の前): 見る・聞く・黒板を進める。
    static const game_production::SystemInfo kSystem{"AI", game_production::SystemPhase::Fixed, -20, &RunAi};
    registry.Contribute(game_production::kSystemPoint, kSystem);
    // スクリプト: sdk/RMAI.h。include していれば、書き出したゲームに入れる。
    registry.Contribute(game_production::kScriptApiPoint, ScriptAiPart());
    static const game_production::ScriptHeaderInfo kHeader{"RMAI.h"};
    registry.Contribute(game_production::kScriptHeaderPoint, kHeader);
}

}  // namespace rm::game_ai

RM_RUNTIME_ENTRY(rm_engine, game_ai, rm::game_ai::RegisterRuntime)
