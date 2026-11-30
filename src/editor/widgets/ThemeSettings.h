#pragma once
// テーマパックが、自分のテーマの色を決め、その設定の画面を出す口 (2026-11-30: マイカラーテーマパック)。
// テーマパックはほかのプラグインと同じく、見た目だけでなくエンジンの動きにかかわってよい。
//
//   - 色: パックを読むとき (App::LoadThemes)、テーマのファイルの色の上に、パックが持っている色を重ねる (`palette`)。
//   - 画面: そのテーマを使っている間だけ、Hub のオプションの「色のテーマ」の下に行とボタン (`button`) が出る。
//     押すと Hub がダイアログを出し、閉じるまで毎フレーム `dialog` を呼ぶ。色を変えたら、Hub が `palette` で
//     もう一度色を聞いて差し替え (theme::SetThemePalette)、すぐ見た目に反映する。
// 核はパックの中身を知らない: どのテーマのものかは `themeId` で、作ったプラグインはレジストリーが覚えている。

#include "editor/widgets/Theme.h"

namespace rm::ui {
class Context;
}

namespace rm::editor::w {

struct ThemeSettingsInfo {
    const char* themeId;  // このパックのテーマの id (テーマのファイルの "id")
    // パックが持っている色を `io` に書く (io にはテーマのファイルの色が入っている)。変えないなら false。
    bool (*palette)(theme::Palette& io);
    const wchar_t* button;  // オプションに出すボタンの文字 (日本語。TrKey で書き、Hub が Tr を通す)
    // ダイアログを描く。閉じるときは false を返す。色を変えたフレームは `changed` を true に。
    bool (*dialog)(ui::Context& c, bool& changed);
};
inline constexpr char kThemeSettingsPoint[] = "core.theme_settings";

}  // namespace rm::editor::w
