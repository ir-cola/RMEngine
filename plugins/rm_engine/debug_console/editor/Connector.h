#pragma once
// デバッグコンソールのエディターの部分: Play 中のゲームビューの上に描く・書き出しの「デバッグコンソールを入れる」(docs/DEBUG_CONSOLE.md)。

#include "editor/plugin/Software.h"

namespace rm::debug_console {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::debug_console
