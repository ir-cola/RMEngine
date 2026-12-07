#include "rm_engine/easy_controls_x_3d/runtime/Register.h"

#include "rm_engine/game_production/runtime/Scripts.h"

// rmgen --builtin rm_engine/easy_controls_x_3d が scripts/ から作る (src/RM.ScriptTemplates.targets)。
extern "C" const RmModule* rm_builtin_scripts__rm_engine__easy_controls_x_3d(const RmApi* api);

namespace rm::easy_controls_x_3d {

void RegisterRuntime(RuntimeRegistry& registry) {
    // テンプレートの版: 中身を変えたら上げる (「自分のスクリプトにする」で写したものの先頭に書く)。
    static const game_production::BuiltinScriptsInfo kScripts{&rm_builtin_scripts__rm_engine__easy_controls_x_3d, "1", "簡易操作"};
    registry.Contribute(game_production::kBuiltinScriptsPoint, kScripts);
}

}  // namespace rm::easy_controls_x_3d

RM_RUNTIME_ENTRY(rm_engine, easy_controls_x_3d, rm::easy_controls_x_3d::RegisterRuntime)
