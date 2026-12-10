#pragma once
// ゲーム UI - 1 回のゲーム (エディターの Play・書き出したゲーム) の言語 (docs/LANGUAGE_DIALOG.md 3 章)。UI のサービスが持ち、
// スクリプトの rm::Lang・会話・画面の UI の描画が読む。
//
//   Start      ゲームの設定の「言語」の文字の表を読み、言語を選ぶ (遊ぶ人の language.json → 最初の言語 → Windows の言語)
//   Set        遊ぶ人が言語を変えた (一覧にある物だけ)。保存する所 (セーブの所) があれば language.json に書く
//   Text       今の言語の文 (TextBook::Find)
//
// 描画 (UiScreenDraw・UI タブ) はサービスを知らないので、Play の間は PlayingLanguage() で今の物を読む (エディターの Play は
// 1 度に 1 つ・書き出したゲームは 1 つ)。Play していないときは、描く側が同じ LoadTextBook と PickLanguage で作る。

#include "base/Json.h"
#include "base/Ref.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_ui/runtime/TextTable.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_ui {

struct UiText;
struct UiInputField;

using AssetBytes = std::function<std::optional<std::string>(const AssetRef&)>;

inline constexpr char kLanguageSaveKind[] = "rm_engine.language";
inline constexpr wchar_t kLanguageFileName[] = L"language.json";  // セーブの所 (input.json の隣)

// language.json の中身: { "kind": "rm_engine.language", "format": 1, "language": "en" }。
json::Value LanguageSaveToJson(std::string_view language);
// 読めない・違う種類: 空。
std::string LanguageFromJson(const json::Value& doc);

// ゲームの設定の文字の表を全部読んで `book` に (上の表が勝つ)。読めない表は `log` に (null: 知らせない)。言語の一覧も入れる。
void LoadTextBook(TextBook& book, const game_production::LanguageSettings& settings, const AssetBytes& asset,
                  const std::function<void(int level, std::string_view text)>& log = nullptr);
// 表を読み直すかを決める印 (表の id と中身から。変わっていなければ同じ値)。
size_t TextBookStamp(const game_production::LanguageSettings& settings, const AssetBytes& asset);

// 文字 (UI) が今出す文: キーがあって表に文があればそれ、無ければ「文字」。`book` が null: いつも「文字」。
const std::string& ShownText(const UiText& t, const TextBook* book, std::string_view lang);
// 入力欄の案内の文 (案内の文字の表のキー → 案内)。
const std::string& ShownPlaceholder(const UiInputField& f, const TextBook* book, std::string_view lang);

class GameLanguage {
public:
    // `saved`: 遊ぶ人が前に選んだ言語 (language.json。空: まだ)。`os`: Windows の言語 (platform::UserLanguage)。
    void Start(const game_production::LanguageSettings& settings, const AssetBytes& asset, std::string_view saved, std::string_view os,
               const std::function<void(int level, std::string_view text)>& log = nullptr);
    bool Started() const { return started_; }
    const std::string& Current() const { return current_; }
    const std::vector<std::string>& List() const { return list_; }
    // 一覧にある言語なら変えて true (一覧の書き方にする)。無い: false (変えない)。
    bool Set(std::string_view language);
    const TextBook& Book() const { return book_; }
    // 今の言語の `key` の文。無い: null。
    const std::string* Find(std::string_view key) const { return book_.Find(key, current_); }

private:
    bool started_ = false;
    std::string current_;
    std::vector<std::string> list_;
    TextBook book_;
};

// セーブの所の language.json を読む (無い・読めない: 空)。
std::string ReadSavedLanguage(const std::filesystem::path& saveFolder);
// 書く (保存する所が空: 何もしないで true)。
bool WriteSavedLanguage(const std::filesystem::path& saveFolder, std::string_view language, std::string* why = nullptr);

// Windows の言語 (platform::UserLanguage。1 回だけ読む)。
const std::string& OsLanguage();

// 描く側 (画面の UI・UI タブ) が使う、今の表と言語: Play の間はそのゲームの物 (PlayingLanguage)、していないときは
// ゲームの設定から作った物 (表の中身が変わったときだけ読み直す。言語は Play を始めたときと同じ選び方で、遊ぶ人の物は見ない)。
class LanguageView {
public:
    void Refresh(const game_production::LanguageSettings& settings, const AssetBytes& asset, bool playing);
    const TextBook* Book() const { return book_; }
    const std::string& Current() const { return current_; }

private:
    TextBook own_;
    size_t stamp_ = 0;
    bool loaded_ = false;
    const TextBook* book_ = nullptr;
    std::string current_;
};

// Play の間の言語 (UI のサービスが入れ、消えるときに外す)。Play していない: null。
const GameLanguage* PlayingLanguage();
void SetPlayingLanguage(const GameLanguage* language);

}  // namespace rm::game_ui
