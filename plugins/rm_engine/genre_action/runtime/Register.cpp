#include "rm_engine/genre_action/runtime/Register.h"

#include "rm_engine/game_production/runtime/Scripts.h"

// rmgen --builtin rm_engine/genre_action が scripts/ から作る (src/RM.ScriptTemplates.targets)。
extern "C" const RmModule* rm_builtin_scripts__rm_engine__genre_action(const RmApi* api);

namespace rm::genre_action {

void RegisterRuntime(RuntimeRegistry& registry) {
    // テンプレートの版: 中身を変えたら上げる (「自分のスクリプトにする」で写したものの先頭に書く)。
    static const game_production::BuiltinScriptsInfo kScripts{&rm_builtin_scripts__rm_engine__genre_action, "1", "ジャンル: 横アクション"};
    registry.Contribute(game_production::kBuiltinScriptsPoint, kScripts);
}

}  // namespace rm::genre_action

RM_RUNTIME_ENTRY(rm_engine, genre_action, rm::genre_action::RegisterRuntime)
