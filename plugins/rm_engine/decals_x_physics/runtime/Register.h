#pragma once
// デカール × 物理 のランタイム部分: テンプレートのスクリプト (../scripts/: 弾の跡を撃つ)。plugins/RuntimePlugins.cpp に並べる。

#include "core/RuntimeRegistry.h"

namespace rm::decals_x_physics {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::decals_x_physics
