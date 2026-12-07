#pragma once
// つなぎ 道 × 物理: 道で動かす間だけ剛体をキネマティックにする (キャラクターは動かさない)
// (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ)。

#include "core/RuntimeRegistry.h"

namespace rm::path_x_physics {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::path_x_physics
