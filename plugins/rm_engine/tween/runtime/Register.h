#pragma once
// Tween のランタイムの部分 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ):
// 部品「動き (Tween)」・システム「Tween」・スクリプトの rm::Tween (sdk/RMTween.h)。

#include "core/RuntimeRegistry.h"

namespace rm::tween {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::tween
