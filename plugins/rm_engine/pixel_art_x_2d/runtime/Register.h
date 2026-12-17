#pragma once
// つなぎ ドット絵 × 2D: ゲームの設定の欄「ドットの画面」と、2D のゲームの絵の描き方 (plugins/RuntimePlugins.cpp に並べる。
// 書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ)。

#include "core/RuntimeRegistry.h"

namespace rm::pixel_art_x_2d {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::pixel_art_x_2d
