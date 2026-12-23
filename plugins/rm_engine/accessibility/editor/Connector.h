#pragma once
// アクセシビリティのエディターの部分: Play 中のゲームビューの上に字幕の帯を描く (docs/ACCESSIBILITY.md 2-c)。

#include "editor/plugin/Software.h"

namespace rm::accessibility {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::accessibility
