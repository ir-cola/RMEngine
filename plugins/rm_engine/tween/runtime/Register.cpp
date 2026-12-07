#include "rm_engine/tween/runtime/Register.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/tween/runtime/Motion.h"
#include "rm_engine/tween/runtime/ScriptTween.h"
#include "rm_engine/tween/runtime/TweenWorld.h"

namespace rm::tween {

void RegisterRuntime(RuntimeRegistry& registry) {
    // 部品「動き (Tween)」: 1 つの物に何個でも (浮き沈み + 回る)。
    static const game_production::ComponentInfo kMotion{.type = &reflect::TypeOf<Motion>, .multiple = true, .folder = "動き"};
    registry.Contribute(game_production::kComponentPoint, kMotion);
    // 毎フレーム (スクリプトの Tick の後。物理は次のフレームの固定の刻みで、その場所へキネマティックに運ぶ)。
    static const game_production::SystemInfo kSystem{"Tween", game_production::SystemPhase::Frame, 0, &RunTween};
    registry.Contribute(game_production::kSystemPoint, kSystem);
    // スクリプト: rm::Tween (sdk/RMTween.h)。部品を使わずスクリプトだけで使っても、書き出したゲームに入る。
    registry.Contribute(game_production::kScriptApiPoint, ScriptTweenPart());
    static const game_production::ScriptHeaderInfo kHeader{"RMTween.h"};
    registry.Contribute(game_production::kScriptHeaderPoint, kHeader);
}

}  // namespace rm::tween

RM_RUNTIME_ENTRY(rm_engine, tween, rm::tween::RegisterRuntime)
