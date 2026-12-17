#pragma once
// ジャンル: 3D アクション のランタイム部分: テンプレートのスクリプト (../scripts/: 3D アクションのゲーム・敵・ボス・回復。エンジンに一緒にコンパイルしたもの) を、
// ゲーム制作の口 builtin_scripts に差し出す。plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ。

#include "core/RuntimeRegistry.h"

namespace rm::genre_action3d {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::genre_action3d
