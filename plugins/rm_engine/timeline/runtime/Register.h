#pragma once
// タイムラインのランタイムの部分 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ):
// 部品「タイムラインを流す」・システム「タイムライン」・スクリプトの rm::Timeline (sdk/RMTimeline.h)。

#include "core/RuntimeRegistry.h"

namespace rm::timeline {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::timeline
