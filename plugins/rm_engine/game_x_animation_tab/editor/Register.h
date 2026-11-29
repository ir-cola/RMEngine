#pragma once
// ゲーム制作 × アニメーション タブ (エディターだけ): アニメーション タブ。選んだエンティティのアニメーターは、
// 3D と 2D のつなぎが口 TabProvider.h で答える (docs/ANIMATION.md 6 章の 20)。

#include "editor/plugin/Software.h"

namespace rm::game_x_animation_tab {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::game_x_animation_tab
