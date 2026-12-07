#pragma once
// つなぎ 道 × 3D: 3D の物 (Transform) のワールドの枠と、物をワールドの位置と向きに置くことを道の口に差し出す
// (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ)。

#include "core/RuntimeRegistry.h"

namespace rm::path_x_3d {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::path_x_3d
