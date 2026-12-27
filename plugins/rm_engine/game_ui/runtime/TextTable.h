#pragma once
// ゲーム UI - ゲームの文字の表 (docs/LANGUAGE_DIALOG.md 3 章)。書き出したゲームの文字を言語ごとに出す (エディターの Tr() とは別)。
// 純粋 (I/O なし): ファイルの型と読み書き、何枚もの表をまとめて引く TextBook、言語の選び方、差し込み。
//
//   .rmtext = { "kind": "rm_engine.text_table", "format": 1,
//               "rows": [ { "key": "title.start", "texts": [ { "lang": "ja", "text": "はじめる" }, … ], "note": "…" } ] }
//
// 言語ごとの文は {lang, text} の並び (言語の順を変えても足しても崩れない)。どの言語があるかはゲームの設定の
// 「言語の一覧」(LanguageSettings::list) が 1 か所。会話 (.rmdialog) の文も同じ TextInLanguage の並びで、同じ PickText で引く。

#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rm::game_ui {

inline constexpr char kTextTableKind[] = "rm_engine.text_table";
inline constexpr char kTextTableExtension[] = ".rmtext";

RM_STRUCT(Label="言語ごとの文")
struct TextInLanguage {
    RM_PROPERTY(Edit, Label="言語", Tooltip="ゲームの設定の「言語の一覧」の記号 (ja・en …)") std::string lang;
    RM_PROPERTY(Edit, Label="文") std::string text;
};

RM_STRUCT(Label="文字の表の行")
struct TextRow {
    RM_PROPERTY(Edit, Label="キー", Tooltip="UI とスクリプトがこの名前で文を引きます (title.start のように、. で分けると探しやすい)") std::string key;
    RM_PROPERTY(Edit, Label="文") std::vector<TextInLanguage> texts;
    RM_PROPERTY(Edit, Label="メモ", Tooltip="訳す人への説明 (ゲームには出ません)") std::string note;
};

RM_STRUCT(Label="文字の表")
struct TextTable {
    RM_PROPERTY(Edit, Label="行") std::vector<TextRow> rows;
};

// ファイルそのもの (kind と format を持つ)。
RM_STRUCT(Label="文字の表のファイル")
struct TextTableFile {
    RM_PROPERTY() std::string kind;
    RM_PROPERTY() int format = 1;
    RM_PROPERTY(Label="行") std::vector<TextRow> rows;
};

// 読む: 文字の表のファイルでない・JSON でない: nullopt と *error (日本語)。`unknowns`: 知らないキー (書き戻す。憲法 6)。
std::optional<TextTable> ReadTextTable(std::string_view bytes, std::string* error = nullptr, reflect::Unknowns* unknowns = nullptr);
std::string WriteTextTable(const TextTable& table, const reflect::Unknowns* unknowns = nullptr);

// 言語の記号どうしが同じか (大文字と小文字は同じに見る。"ja-JP" と "ja-jp")。
bool SameLanguage(std::string_view a, std::string_view b);
// 地域を外した記号 ("en-US" → "en"、"zh-Hans-CN" → "zh"。無ければそのまま)。
std::string_view BaseLanguage(std::string_view code);

// 遊ぶ人の言語を選ぶ (3 章): `saved` (遊ぶ人が選んだ物) が一覧にあればそれ、無ければ `start` (ゲームの設定の「最初の言語」)、
// それも空なら `os` (Windows の言語 "ja-JP") を一覧から探す (同じ → 地域を外して同じ → 一覧の 1 つ目)。
// 返すのは一覧の書き方 ("ja")。一覧が空: `saved` / `start` / `os` の地域を外した物の最初の空でない物。
std::string PickLanguage(std::span<const std::string> list, std::string_view saved, std::string_view start, std::string_view os);

// 言語ごとの文の並びから、`lang` の文 (空でない物): その言語 → 地域を外した言語 → `fallback` の順の言語。無い: null。
const std::string* PickText(std::span<const TextInLanguage> texts, std::string_view lang, std::span<const std::string> fallback);
// `texts` の `lang` の文 (空でも。無い: null)。パネルの欄が読む。
const std::string* TextFor(std::span<const TextInLanguage> texts, std::string_view lang);
// `texts` の `lang` の文を `text` に (無ければ足す。空にしても欄は残す)。
void SetTextFor(std::vector<TextInLanguage>& texts, std::string_view lang, std::string text);

// 何枚もの文字の表をまとめて引く物 (1 回のゲーム・エディターの見た目)。同じキーは先に足した表が勝つ。
class TextBook {
public:
    void Clear();
    void Add(const TextTable& table);
    // 言語の一覧 (今の言語に文が無いときに順に探す)。
    void SetFallback(std::vector<std::string> languages) { fallback_ = std::move(languages); }
    const std::vector<std::string>& Fallback() const { return fallback_; }
    // `key` の `lang` の文 (PickText の順)。キーが無い・どの言語にも文が無い: null。
    const std::string* Find(std::string_view key, std::string_view lang) const;
    bool Has(std::string_view key) const;
    size_t Size() const { return rows_.size(); }

private:
    struct Hash {
        using is_transparent = void;
        size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
    };
    std::unordered_map<std::string, std::vector<TextInLanguage>, Hash, std::equal_to<>> rows_;
    std::vector<std::string> fallback_;
};

// `pattern` の {0} {1} … に `args` を入れる ({{ と }} は { と } そのもの。番号が無い・範囲の外: そのまま残す)。
std::string FormatText(std::string_view pattern, std::span<const std::string> args);
// `pattern` の {名前} を `value(名前)` に (nullopt: そのまま残す。{{ と }} は { と })。会話の文のグローバル変数。
std::string FillNames(std::string_view pattern, const std::function<std::optional<std::string>(std::string_view name)>& value);

}  // namespace rm::game_ui
