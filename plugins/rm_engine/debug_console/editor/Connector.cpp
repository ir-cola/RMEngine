#include "rm_engine/debug_console/editor/Connector.h"

#include "rm_engine/debug_console/runtime/ConsoleDraw.h"
#include "rm_engine/game_production/editor/GameExport.h"

namespace rm::debug_console {

namespace {

bool Wanted(const game_production::ExportSettings& settings) { return settings.debugConsole; }

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    // Play 中のゲームビューの上 (書き出したゲームは自分のものを登録する: runtime/Register.cpp の RegisterForGame)。
    registry.Contribute(game_production::kScreenDrawPoint, ConsoleDrawPart());
    // 書き出し: 「デバッグコンソールを入れる」がオンのときだけ、このプラグインをゲームに入れる。
    static const game_production::ExportInclude kInclude{&Wanted};
    registry.Contribute(game_production::kExportIncludePoint, kInclude);
}

}  // namespace rm::debug_console
