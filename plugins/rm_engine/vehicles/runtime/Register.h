#pragma once
// 乗り物 のランタイム部分: 部品「乗り物」、物理の前と後のシステム、スクリプト向けの部分 (RMVehicle.h)、テンプレートの
// スクリプト (../scripts/: 乗り物の操作)。plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY でリンクする。

#include "core/RuntimeRegistry.h"

namespace rm::vehicles {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::vehicles
