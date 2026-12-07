#pragma once
// 簡易操作 × 3D のランタイム部分 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ):
// テンプレートのスクリプト 簡易移動・簡易カメラ (../scripts/。エンジンに一緒にコンパイルしたもの) を、ゲーム制作の
// 口 builtin_scripts に差し出す (docs/NEXT_DESIGN.md 6-0)。

#include "core/RuntimeRegistry.h"

namespace rm::easy_controls_x_3d {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::easy_controls_x_3d
