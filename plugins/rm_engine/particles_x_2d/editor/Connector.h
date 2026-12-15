#pragma once
// つなぎ パーティクル × 2D のエディターの部分 (plugins/BuiltinPlugins.cpp に並べる): パーティクルのタブで
// Transform 2D の物を選んだときのプレビュー (2D の絵と同じ描き方: ParticleCanvas2D)。

#include "editor/plugin/Software.h"

namespace rm::particles_x_2d {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::particles_x_2d
