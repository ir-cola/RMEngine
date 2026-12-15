#include "rm_engine/decals_x_physics/runtime/Register.h"

#include "rm_engine/game_production/runtime/Scripts.h"

// rmgen --builtin rm_engine/decals_x_physics が scripts/ から作る (src/RM.ScriptTemplates.targets)。
extern "C" const RmModule* rm_builtin_scripts__rm_engine__decals_x_physics(const RmApi* api);

namespace rm::decals_x_physics {

void RegisterRuntime(RuntimeRegistry& registry) {
    // テンプレートの版: 中身を変えたら上げる (「自分のスクリプトにする」で写したものの先頭に書く)。
    static const game_production::BuiltinScriptsInfo kScripts{&rm_builtin_scripts__rm_engine__decals_x_physics, "1", "デカール"};
    registry.Contribute(game_production::kBuiltinScriptsPoint, kScripts);
}

}  // namespace rm::decals_x_physics

RM_RUNTIME_ENTRY(rm_engine, decals_x_physics, rm::decals_x_physics::RegisterRuntime)
