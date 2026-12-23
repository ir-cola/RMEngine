#pragma once
// ゲーム制作 × エフェクト のエディターの部分 (plugins/BuiltinPlugins.cpp に並べる): .rmeffect のファイルの種類・タブ「エフェクト」
// (EffectTab.h)・追加 ▸ エフェクト ▸ エフェクト・階層の印。

#include "editor/plugin/Software.h"

namespace rm::game_x_effects {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::game_x_effects
