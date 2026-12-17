#pragma once
// つなぎ アクセシビリティ × 会話 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ。docs/ACCESSIBILITY.md 2-c):
// 会話の窓の「字幕でも出す」がオンの会話の行を、字幕の帯へ (話す人の名前つき)。

#include "core/RuntimeRegistry.h"

namespace rm::accessibility_x_dialog {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::accessibility_x_dialog
