#pragma once
// ゲーム制作 × エフェクト のランタイムの部分 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ):
// 部品「エフェクト」・システム「エフェクト」・3D の絵の描き手・スクリプトの rm::Effects (sdk/RMEffects.h)。

#include "core/RuntimeRegistry.h"

namespace rm::game_x_effects {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::game_x_effects
