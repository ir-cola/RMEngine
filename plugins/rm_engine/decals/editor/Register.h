#pragma once
// デカール のエディター部分: 部品「デカール」の見た目 (階層の絵) と、シーンビューの箱の線。plugins/BuiltinPlugins.cpp に並べる。

#include "editor/plugin/Software.h"

namespace rm::decals {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::decals
