#pragma once
// かなを漢字の候補に (画面のキーボードの「漢字に変換」)。Windows の日本語の辞書を借りる
// (Windows.Data.Text.TextConversionGenerator: ゲームに辞書を入れない)。候補は少し後に来る。

#include <optional>
#include <string>
#include <vector>

namespace rm::game_ui {

// 読み `reading` (ひらがな) の漢字の候補。まだ来ていない (聞いた / 聞いている) なら nullopt: 次のフレームに
// また聞く。日本語の入力が無い PC・失敗したときは空。どのスレッドから呼んでもよい (COM を始めたスレッド)。
std::optional<std::vector<std::wstring>> KanaCandidates(const std::wstring& reading);

}  // namespace rm::game_ui
