#pragma once
// マイカラーテーマパック: 色を全部自分で決めるテーマ「マイカラー」1 つ (2026-11-30)。
//
//   - 色の元はテーマのファイル (themes/my_color.json)。自分で決めた色は
//     %APPDATA%\RM_Engine\PluginSettings\rm_engine.theme_mycolor.json に保存し、パックを読むたびにファイルの色の上に重ねる
//     (口 core.theme_settings: editor/widgets/ThemeSettings.h)。
//   - このテーマを使っている間だけ、Hub のオプションの「色のテーマ」の下に「色を決める…」が出る。押すと色を決める
//     ダイアログ: すべての色を R G B (0 .. 255) で (MyColors.h。インスペクターが描く)。変えるとすぐ見た目に出て、
//     すぐ保存する。「黒から始める」「白から始める」で組み込みのテーマの色に戻せる。選んだ所の色がテーマの決まり
//     (theme::SelectionStandsOut) に合わないときは、ダイアログに注意を出す (保存はする: 決めるのは使う人)。

#include "editor/plugin/Software.h"

namespace rm::theme_mycolor {

void RegisterEditor(editor::PluginRegistry& registry);

}  // namespace rm::theme_mycolor
