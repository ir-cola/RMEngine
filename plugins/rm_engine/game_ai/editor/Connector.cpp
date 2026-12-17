#include "rm_engine/game_ai/editor/Connector.h"

#include "editor/assets/AssetFileType.h"
#include "editor/lang/Lang.h"
#include "rm_engine/game_ai/editor/AiLines.h"
#include "rm_engine/game_ai/editor/AiTab.h"
#include "rm_engine/game_ai/runtime/AiRules.h"
#include "rm_engine/game_production/editor/SceneView.h"

namespace rm::game_ai {

void RegisterEditor(editor::PluginRegistry& registry) {
    // シーンビューの線: 視界の扇・聞こえる円・相手への線 (止めているときは選んだ物、Play 中は全部)。
    static const game_production::SceneLinesInfo kLines{.lines = &AiSceneLines};
    registry.Contribute(game_production::kSceneLinesPoint, kLines);
    // AI の状態とルール (.rmai): 部品「AI」の「ルール」に入れる。
    static const editor::AssetFileType kRulesFile{
        .extension = kRulesExtension,
        .kind = kRulesKind,
        .type = &reflect::TypeOf<AiRules>,
        .label = editor::TrKey(L"AI (状態とルール)"),
        .newName = editor::TrKey(L"新しい AI"),
        .folder = "AI",
        .note = editor::TrKey(L"部品「AI」の「ルール」に入れると、ルールが上から調べられ、当たった行の状態の動き (見回り・追う・探す …) をします。中身はタブ「AI」で作ります"),
    };
    registry.Contribute(editor::kAssetFileTypePoint, kRulesFile);
    // タブ「AI」: 選んだ AI の状態とルールを、ルールの並びで作る (アニメーションのタブと同じ形)。
    static const game_production::ViewPanelInfo kTab{"ai", editor::TrKey(L"AI"), &CreateAiTab};
    registry.Contribute(game_production::kViewPanelPoint, kTab);
}

}  // namespace rm::game_ai
