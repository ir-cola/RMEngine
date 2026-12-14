#pragma once
// 乗り物 のエディター部分: 部品「乗り物」のタイヤとサスペンションを、シーンビュー (3D) のシーンの上に線で描く (ツールバーの
// 形 で、選んだもの / すべて)。部品・システム・スクリプト向けの部分はランタイム部分 (runtime/Register.cpp) のもの。

#include "editor/plugin/Software.h"

namespace rm::vehicles {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::vehicles
