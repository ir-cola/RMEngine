#include "rm_engine/accessibility/editor/Connector.h"

#include "rm_engine/accessibility/runtime/SubtitleDraw.h"

namespace rm::accessibility {

void RegisterEditor(editor::PluginRegistry& registry) {
    // Play 中のゲームビューの上 (書き出したゲームは自分のものを登録する: runtime/Register.cpp の RegisterForGame)。
    registry.Contribute(game_production::kScreenDrawPoint, SubtitleDrawPart());
}

}  // namespace rm::accessibility
