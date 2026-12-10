#pragma once
// 簡易操作 × 2D のランタイム部分 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ):
// テンプレートのスクリプト 簡易移動 (2D 横から)・簡易移動 (2D 上から)・簡易カメラ (2D) (../scripts/。エンジンに一緒に
// コンパイルしたもの) を、ゲーム制作の口 builtin_scripts に差し出す (docs/NEXT_DESIGN.md 6-0・6-d)。

#include "core/RuntimeRegistry.h"

namespace rm::easy_controls_x_2d {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::easy_controls_x_2d
