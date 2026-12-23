#pragma once
// ゲームの AI のランタイム部分: 部品「目と耳」・システム「AI」・スクリプト (RMAI.h)。
// plugins/RuntimePlugins.cpp に並べる。これを使う書き出したゲームは、RM_RUNTIME_ENTRY (Register.cpp) でリンクする。

#include "core/RuntimeRegistry.h"

namespace rm::game_ai {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::game_ai
