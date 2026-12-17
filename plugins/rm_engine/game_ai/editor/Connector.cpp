#include "rm_engine/game_ai/editor/Connector.h"

#include "rm_engine/game_ai/editor/AiLines.h"
#include "rm_engine/game_production/editor/SceneView.h"

namespace rm::game_ai {

void RegisterEditor(editor::PluginRegistry& registry) {
    // シーンビューの線: 視界の扇・聞こえる円・相手への線 (止めているときは選んだ物、Play 中は全部)。
    static const game_production::SceneLinesInfo kLines{.lines = &AiSceneLines};
    registry.Contribute(game_production::kSceneLinesPoint, kLines);
}

}  // namespace rm::game_ai
