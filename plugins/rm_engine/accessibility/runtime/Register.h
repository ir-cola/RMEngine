#pragma once
// アクセシビリティのランタイムの部分 (plugins/RuntimePlugins.cpp に並べる。docs/ACCESSIBILITY.md):
// 遊ぶ人の設定の組 "accessibility" (ゲーム制作の口 kPlayerOptionPoint) と、それを効かせるサービス。
// 書き出したゲームには、このプラグインが入っていれば入る (ゲーム制作の書き出しが組を出すプラグインを入れる)。

#include "core/RuntimeRegistry.h"

namespace rm::accessibility {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::accessibility
