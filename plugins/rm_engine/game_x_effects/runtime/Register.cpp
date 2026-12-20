#include "rm_engine/game_x_effects/runtime/Register.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/WorldDraw.h"
#include "rm_engine/game_x_effects/runtime/EffectDraw.h"
#include "rm_engine/game_x_effects/runtime/EffectSource.h"
#include "rm_engine/game_x_effects/runtime/EffectWorld.h"
#include "rm_engine/game_x_effects/runtime/ScriptEffects.h"

namespace rm::game_x_effects {

void RegisterRuntime(RuntimeRegistry& registry) {
    // 部品「エフェクト」(1 つの物に 1 つ)。
    static const game_production::ComponentInfo kSource{.type = &reflect::TypeOf<EffectSource>, .folder = "エフェクト"};
    registry.Contribute(game_production::kComponentPoint, kSource);
    // 毎フレーム (スクリプトの Tick の後): 時刻を進め、終わりを知らせる。
    static const game_production::SystemInfo kSystem{"エフェクト", game_production::SystemPhase::Frame, 0, &RunEffects};
    registry.Contribute(game_production::kSystemPoint, kSystem);
    // 3D の絵に描く: シーンビュー、ゲームビュー、書き出したゲーム。
    static const game_x_3d::WorldDrawInfo kDraw{&CreateEffectDraw};
    registry.Contribute(game_x_3d::kWorldDrawPoint, kDraw);
    // スクリプト: rm::Effects (sdk/RMEffects.h)。部品を使うので書き出したゲームに入る。ヘッダーからも入るように。
    registry.Contribute(game_production::kScriptApiPoint, ScriptEffectsPart());
    static const game_production::ScriptHeaderInfo kHeader{"RMEffects.h"};
    registry.Contribute(game_production::kScriptHeaderPoint, kHeader);
}

}  // namespace rm::game_x_effects

RM_RUNTIME_ENTRY(rm_engine, game_x_effects, rm::game_x_effects::RegisterRuntime)
