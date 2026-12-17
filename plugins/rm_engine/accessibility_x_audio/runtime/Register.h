#pragma once
// つなぎ アクセシビリティ × 音 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ。docs/ACCESSIBILITY.md):
// 遊ぶ人の音量 (全体・BGM・効果音) を音のサービスに書く。

#include "core/RuntimeRegistry.h"

namespace rm::accessibility_x_audio {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::accessibility_x_audio
