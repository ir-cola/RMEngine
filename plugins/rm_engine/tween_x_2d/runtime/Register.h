#pragma once
// つなぎ Tween × 2D: Transform 2D の位置・回転・大きさと、スプライトの色を Tween の口に差し出す
// (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ)。

#include "core/RuntimeRegistry.h"

namespace rm::tween_x_2d {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::tween_x_2d
