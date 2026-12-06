#include "rm_engine/game_x_animation_tab/editor/Register.h"

#include "editor/lang/Lang.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_x_animation_tab/editor/AnimationTab.h"

namespace rm::game_x_animation_tab {

void RegisterEditor(editor::PluginRegistry& registry) {
    // アニメーション タブ: 選んだアニメーターの状態とルール (.rmanim) を、ルールの並びで作る。
    static const game_production::ViewPanelInfo kTab{"animation", editor::TrKey(L"アニメーション"), &CreateAnimationTab};
    registry.Contribute(game_production::kViewPanelPoint, kTab);
}

}  // namespace rm::game_x_animation_tab
