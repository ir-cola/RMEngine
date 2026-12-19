#include "rm_engine/timeline/runtime/Register.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/timeline/runtime/Director.h"
#include "rm_engine/timeline/runtime/ScriptTimeline.h"
#include "rm_engine/timeline/runtime/TimelineWorld.h"

namespace rm::timeline {

void RegisterRuntime(RuntimeRegistry& registry) {
    // 部品「タイムラインを流す」(1 つの物に 1 つ)。
    static const game_production::ComponentInfo kDirector{.type = &reflect::TypeOf<Director>, .folder = "動き"};
    registry.Contribute(game_production::kComponentPoint, kDirector);
    // 毎フレーム (スクリプトの Tick の後。Tween より前: 同じ物を両方で動かすと Tween が勝つ)。
    static const game_production::SystemInfo kSystem{"タイムライン", game_production::SystemPhase::Frame, -1, &RunTimeline};
    registry.Contribute(game_production::kSystemPoint, kSystem);
    // スクリプト: rm::Timeline (sdk/RMTimeline.h)。部品を使うので書き出したゲームに入る。ヘッダーからも入るように。
    registry.Contribute(game_production::kScriptApiPoint, ScriptTimelinePart());
    static const game_production::ScriptHeaderInfo kHeader{"RMTimeline.h"};
    registry.Contribute(game_production::kScriptHeaderPoint, kHeader);
}

}  // namespace rm::timeline

RM_RUNTIME_ENTRY(rm_engine, timeline, rm::timeline::RegisterRuntime)
