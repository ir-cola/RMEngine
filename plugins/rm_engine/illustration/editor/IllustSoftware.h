#pragma once
// 絵のソフト (イラスト) のプラグインのエディター側: ソフト「イラスト」を足す。設計: docs/PAINT.md。
// キャンバス・道具・道具の設定・色のパネルと、核の階層 (レイヤー)・インスペクター (選んだレイヤーの性質) を使う。

#include "editor/plugin/Software.h"

namespace rm::illustration {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::illustration
