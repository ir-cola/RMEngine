#pragma once
// つなぎ ドット絵 × 2D のエディターの部分: 新しいスプライトとカメラ (2D) の既定の値を、ゲームの設定の「ドットの画面」に
// 合わせる (ゲーム制作の口 kNewComponentPoint。plugins/BuiltinPlugins.cpp に並べる)。

#include "editor/plugin/Software.h"

namespace rm::pixel_art_x_2d {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::pixel_art_x_2d
