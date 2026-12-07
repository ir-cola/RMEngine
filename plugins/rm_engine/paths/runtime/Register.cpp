#include "rm_engine/paths/runtime/Register.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/paths/runtime/PathComponents.h"
#include "rm_engine/paths/runtime/PathWorld.h"
#include "rm_engine/paths/runtime/ScriptPath.h"

// rmgen --builtin rm_engine/paths が scripts/ から作る (src/RM.ScriptTemplates.targets)。
extern "C" const RmModule* rm_builtin_scripts__rm_engine__paths(const RmApi* api);

namespace rm::path {

void RegisterRuntime(RuntimeRegistry& registry) {
    // 部品「道」(道の物) と「道に沿って動く」(動かしたい物)。
    static const game_production::ComponentInfo kPath{.type = &reflect::TypeOf<Path>, .folder = "動き"};
    registry.Contribute(game_production::kComponentPoint, kPath);
    static const game_production::ComponentInfo kFollower{.type = &reflect::TypeOf<PathFollower>, .folder = "動き"};
    registry.Contribute(game_production::kComponentPoint, kFollower);
    // 毎フレーム (Tween と同じ所: スクリプトの Tick の後。物理は次のフレームの固定の刻みで、その場所へキネマティックに運ぶ)。
    static const game_production::SystemInfo kSystem{"道", game_production::SystemPhase::Frame, 0, &RunPath};
    registry.Contribute(game_production::kSystemPoint, kSystem);
    // スクリプト: rm::Path (sdk/RMPath.h)。部品を使わずスクリプトだけで使っても、書き出したゲームに入る。
    registry.Contribute(game_production::kScriptApiPoint, ScriptPathPart());
    registry.Contribute(game_production::kScriptApiPoint, ScriptPathPart2());  // (版 2: 分岐と合流。古いスクリプトは版 1 を探す)
    static const game_production::ScriptHeaderInfo kHeader{"RMPath.h"};
    registry.Contribute(game_production::kScriptHeaderPoint, kHeader);
    // テンプレートのスクリプト「道のイベントを出す」。版: 中身を変えたら上げる (「自分のスクリプトにする」で写したものの先頭に書く)。
    static const game_production::BuiltinScriptsInfo kScripts{&rm_builtin_scripts__rm_engine__paths, "1", "動き"};
    registry.Contribute(game_production::kBuiltinScriptsPoint, kScripts);
}

}  // namespace rm::path

RM_RUNTIME_ENTRY(rm_engine, paths, rm::path::RegisterRuntime)
