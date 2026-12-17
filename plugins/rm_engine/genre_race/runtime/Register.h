#pragma once
// ジャンル: レース のランタイム部分: テンプレートのスクリプト (../scripts/: レースのゲーム・レースの車。エンジンに一緒にコンパイルしたもの) を、
// ゲーム制作の口 builtin_scripts に差し出す。plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ。

#include "core/RuntimeRegistry.h"

namespace rm::genre_race {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::genre_race
