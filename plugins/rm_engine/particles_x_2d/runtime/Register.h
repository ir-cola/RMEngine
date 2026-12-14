#pragma once
// つなぎ パーティクル × 2D (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ):
// 部品「パーティクル」を Transform 2D の物に付けると、2D の絵 (シーンビュー・ゲームビュー・書き出したゲーム) に
// スプライトとの前後に合わせて出す (ParticleDraw2D.h)。

#include "core/RuntimeRegistry.h"

namespace rm::particles_x_2d {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::particles_x_2d
