#pragma once
// タイムラインのエディターの部分 (plugins/BuiltinPlugins.cpp): アセットの種類 .rmtimeline (作成 ▸ タイムライン) と
// タブ「タイムライン」(下の段)。

#include "editor/plugin/Software.h"

namespace rm::timeline {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::timeline
