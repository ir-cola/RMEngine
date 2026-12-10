#pragma once
// ゲーム UI × 3D のエディターの部分: 階層の 追加 ▸ UI ▸ 3D の世界の UI (名札と HP バーの入ったキャンバスを、Transform と
// 「3D の世界に置く」付きで作る。物を選んでいればその子に = 一緒に動く)。中身は UI タブで作る (UI タブは 3D の世界の
// キャンバスを、基準の解像度の形のまま真ん中に出す: game_ui の CardsOf)。

#include "editor/plugin/Software.h"

namespace rm::game_ui_x_3d {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::game_ui_x_3d
