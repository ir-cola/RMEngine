#pragma once
// デカール のランタイム部分: 部品「デカール」、一時的な物の時間を進めるシステム、描き手 (口 world_meshes)、スクリプト向けの部分
// (RMDecals.h)。plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY でリンクする。

#include "core/RuntimeRegistry.h"

namespace rm::decals {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::decals
