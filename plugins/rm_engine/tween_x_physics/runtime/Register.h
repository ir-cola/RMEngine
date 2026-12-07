#pragma once
// つなぎ Tween × 物理: 位置・回転を Tween で動かす間だけ剛体をキネマティックにする (キャラクターは動かさない)
// (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ)。

#include "core/RuntimeRegistry.h"

namespace rm::tween_x_physics {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::tween_x_physics
