#include "rm_engine/genre_action3d/runtime/Register.h"

#include "rm_engine/game_production/runtime/Scripts.h"

// rmgen --builtin rm_engine/genre_action3d が scripts/ から作る (src/RM.ScriptTemplates.targets)。
extern "C" const RmModule* rm_builtin_scripts__rm_engine__genre_action3d(const RmApi* api);

namespace rm::genre_action3d {

void RegisterRuntime(RuntimeRegistry& registry) {
    // テンプレートの版: 中身を変えたら上げる (「自分のスクリプトにする」で写したものの先頭に書く)。
    static const game_production::BuiltinScriptsInfo kScripts{&rm_builtin_scripts__rm_engine__genre_action3d, "1", "ジャンル: 3D アクション"};
    registry.Contribute(game_production::kBuiltinScriptsPoint, kScripts);
}

}  // namespace rm::genre_action3d

RM_RUNTIME_ENTRY(rm_engine, genre_action3d, rm::genre_action3d::RegisterRuntime)
