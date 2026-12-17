#pragma once
// ジャンル: 横アクション のランタイム部分: テンプレートのスクリプト (../scripts/: 横アクションのゲーム・敵・拾う物・中間地点・ゴール・飾り。エンジンに一緒にコンパイルしたもの) を、
// ゲーム制作の口 builtin_scripts に差し出す。plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ。

#include "core/RuntimeRegistry.h"

namespace rm::genre_action {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::genre_action
