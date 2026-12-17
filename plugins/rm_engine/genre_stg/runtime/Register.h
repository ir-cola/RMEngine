#pragma once
// ジャンル: STG のランタイム部分: テンプレートのスクリプト (../scripts/: STG のゲーム・自機・敵・ボス・弾・アイテム・
// 消える飾り・流れる背景。エンジンに一緒にコンパイルしたもの) を、ゲーム制作の口 builtin_scripts に差し出す。
// plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ。

#include "core/RuntimeRegistry.h"

namespace rm::genre_stg {

void RegisterRuntime(RuntimeRegistry& registry);

}  // namespace rm::genre_stg
