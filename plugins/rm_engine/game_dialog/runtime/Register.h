#pragma once
// 会話のランタイムの部分 (書き出したゲームにも要る物: plugins/RuntimePlugins.cpp に並べる): 部品「会話の窓 (UI)」、
// 会話を動かすサービス、スクリプトの部分 (docs/LANGUAGE_DIALOG.md)。

#include "core/RuntimeRegistry.h"

namespace rm::game_dialog {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::game_dialog
