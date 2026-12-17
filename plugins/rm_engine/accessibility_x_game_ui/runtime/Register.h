#pragma once
// つなぎ アクセシビリティ × ゲーム UI (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ。docs/ACCESSIBILITY.md):
// 遊ぶ人の「文字の大きさ」をゲーム UI の値の置き場 (game_ui::SetTextScale) に書く。

#include "core/RuntimeRegistry.h"

namespace rm::accessibility_x_game_ui {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::accessibility_x_game_ui
