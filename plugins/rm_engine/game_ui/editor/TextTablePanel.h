#pragma once
// ゲーム UI - パネル「文字の表」(docs/LANGUAGE_DIALOG.md 3 章)。ゲーム制作のパネル (ViewPanelInfo: シーンとゲームの隣のタブ)。
// ゲームの設定の「言語」の「文字の表」(.rmtext) を開いて、行 = キー・列 = 言語の表で書く。
//
//   ┌ [文字の表.rmtext ▾]  [🔍 さがす____]                             [＋ 行] ┐
//   │ キー            日本語 (ja)          英語 (en)          メモ           │
//   │ title.start     はじめる             Start              タイトルの…  🗑 │
//   │ title.quit      おわる               (未訳)                         🗑 │
//   └ 2 行・未訳 1                                                          ┘
//
// 列の言語 = ゲームの設定の「言語の一覧」(と、表にだけある言語)。空の欄は「(未訳)」と薄く出る (ゲームでは一覧の次の言語の文)。
// キーが空・2 つある行は ⚠。編集は全部、文字の表のファイルへの Undo の 1 件 (editor::AssetContentCommand。1 つの欄に打つ間は 1 件)。
// 表が無いとき: 「文字の表を作る」で Assets/Text に作り、ゲームの設定の「言語」の「文字の表」に足す (Undo の 1 件)。
//
// ファイルの種類「文字の表」(作成 ▸ 文字の表) もここで出す (RegisterTextTableFileType)。

#include "editor/plugin/Software.h"
#include "rm_engine/game_production/editor/SceneView.h"

#include <memory>
#include <string>

namespace rm::game_ui {

std::unique_ptr<game_production::SceneView> CreateTextTablePanel();
void RegisterTextTableFileType(editor::PluginRegistry& registry);

// 言語の記号の見せ方: 「日本語 (ja)」(知っている記号だけ名前を付ける。名前は画面の言語で)。
std::wstring LanguageLabel(const std::string& code);

}  // namespace rm::game_ui
