#pragma once
// マイカラー: 自分で決める色の全部 (2026-11-30)。ここに 1 度だけ書く: 保存・読み込み・色を決める画面
// (インスペクター) はこの記述から作る (憲法 1・9)。色はどれも R G B (0 .. 255) で見せて受け取る (Rgb)。
// テーマの色の組 (theme::Palette) との写し合いは MyColor.cpp の 1 つの表で。純粋 - tests/TestTheme.cpp でテストする。

#include "core/reflect/Reflect.h"
#include "editor/widgets/Theme.h"

namespace rm::theme_mycolor {

RM_STRUCT(Label="マイカラー")
struct MyColors {
    // よく変える 3 つを先に (ユーザーの言い方: メインカラー・選択カラー・選択不可カラー)。
    RM_PROPERTY(Edit, Rgb, Label="メインカラー", Tooltip="ボタン・チェック・選んだ印などの色") Color accent;
    RM_PROPERTY(Edit, Rgb, Label="選択カラー", Tooltip="選んだ行・項目の地の色") Color selected;
    RM_PROPERTY(Edit, Rgb, Label="選択不可カラー", Tooltip="使えないボタンや、いちばん薄い文字の色") Color textFaint;
    RM_PROPERTY(Edit, Rgb, Label="メインカラー (乗せたとき)") Color accentHover;
    RM_PROPERTY(Edit, Rgb, Label="メインカラー (押したとき)") Color accentPressed;
    RM_PROPERTY(Edit, Label="明るいテーマ", Tooltip="オン: 白っぽいテーマとして描く (面の光り方・ロゴの色)") bool light = false;
    RM_PROPERTY(Edit, Rgb, Label="背景") Color bg;
    RM_PROPERTY(Edit, Rgb, Label="左の欄・帯") Color sidebar;
    RM_PROPERTY(Edit, Rgb, Label="タイトルバー") Color caption;
    RM_PROPERTY(Edit, Rgb, Label="パネル") Color panel;
    RM_PROPERTY(Edit, Rgb, Label="パネルの見出し") Color panelHeader;
    RM_PROPERTY(Edit, Rgb, Label="入力欄") Color field;
    RM_PROPERTY(Edit, Rgb, Label="マウスを乗せた所") Color hover;
    RM_PROPERTY(Edit, Rgb, Label="押した所") Color pressed;
    RM_PROPERTY(Edit, Rgb, Label="枠の線") Color border;
    RM_PROPERTY(Edit, Rgb, Label="枠の線 (乗せたとき)") Color borderHover;
    RM_PROPERTY(Edit, Rgb, Label="文字") Color text;
    RM_PROPERTY(Edit, Rgb, Label="薄い文字") Color textDim;
    RM_PROPERTY(Edit, Rgb, Label="エラーの色") Color danger;
    RM_PROPERTY(Edit, Rgb, Label="警告の色") Color warn;
    RM_PROPERTY(Edit, Rgb, Label="フォルダー") Color folder;
    RM_PROPERTY(Edit, Rgb, Label="スクロールのつまみ") Color scrollThumb;
    RM_PROPERTY(Edit, Rgb, Label="スクロールのつまみ (乗せたとき)") Color scrollThumbHot;
    RM_PROPERTY(Edit, Rgb, Label="影の色", Tooltip="濃さ (透けぐあい) は元のまま") Color shadow;
    RM_PROPERTY(Edit, Rgb, Label="ダイアログの後ろ", Tooltip="濃さ (透けぐあい) は元のまま") Color dim;
};

// テーマの色の組と写し合う (どの色も、表の 1 行で対応する)。タイトルバーは不透明。
MyColors FromPalette(const editor::theme::Palette& p);
editor::theme::Palette ToPalette(const MyColors& c);

}  // namespace rm::theme_mycolor
