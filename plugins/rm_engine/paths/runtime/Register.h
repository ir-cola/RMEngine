#pragma once
// 道のランタイムの部分 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ):
// 部品「道」・「道に沿って動く」・システム「道」・スクリプトの rm::Path (sdk/RMPath.h)・テンプレートのスクリプト
// 「道のイベントを出す」(scripts/)。

#include "core/RuntimeRegistry.h"

namespace rm::path {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::path
