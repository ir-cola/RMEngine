#pragma once
// 物理のエディター: 「鎖を作る…」(docs/PHYSICS_JOINTS.md 5 章)。階層で 2 つの物を選んで右クリック → ダイアログで
// 輪の数・形・太さ・関節の種類・質量を決め、2 つの間に輪 (剛体・コライダー・関節) を並べる。作った物は 1 つの親
// 「鎖」の下にまとめ、Undo 1 回。並べる計算とシーンに足すのは ChainLayout.h (純粋)、ここはダイアログ。

#include "editor/plugin/Software.h"

namespace rm::physics {

// 階層の右クリックメニューの行 (game_production::kSelectionActionPoint) を足す。
void RegisterChain(editor::PluginRegistry& registry);

}  // namespace rm::physics
