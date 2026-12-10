#pragma once
// 会話のファイル (.rmdialog) の型と読み書き、進め方 (docs/LANGUAGE_DIALOG.md 6 章)。純粋: 画面もサービスも知らない。
// 行は上から順に実行する (線でつながない)。文は言語ごと (中身は文字の表と同じ型)。`@キー` はゲームの文字の表を引く。

#include "base/Ref.h"
#include "core/reflect/Data.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/Globals.h"
#include "rm_engine/game_ui/runtime/TextTable.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_dialog {

inline constexpr char kDialogKind[] = "rm_engine.dialog";
inline constexpr char kDialogExtension[] = ".rmdialog";
inline constexpr int kDialogStepLimit = 10000;  // 1 回の進め方で実行する行の上限 (飛ぶの輪で固まらない)

RM_ENUM(Label="会話の行の種類")
enum class DialogLineKind {
    RM_ITEM(Label="話す") Say,
    RM_ITEM(Label="選ぶ") Choice,
    RM_ITEM(Label="もし") If,
    RM_ITEM(Label="変数を変える") Set,
    RM_ITEM(Label="イベント") Event,
    RM_ITEM(Label="印") Mark,
    RM_ITEM(Label="飛ぶ") Jump,
    RM_ITEM(Label="終わる") End,
};

RM_ENUM(Label="比べ方")
enum class DialogCompare {
    RM_ITEM(Label="=") Equal,
    RM_ITEM(Label="≠") NotEqual,
    RM_ITEM(Label="<") Less,
    RM_ITEM(Label="≤") LessOrEqual,
    RM_ITEM(Label=">") Greater,
    RM_ITEM(Label="≥") GreaterOrEqual,
    RM_ITEM(Label="ON") On,
    RM_ITEM(Label="OFF") Off,
};

RM_STRUCT(Label="会話の条件")
struct DialogCondition {
    RM_PROPERTY(Edit, Label="変数", Tooltip="ゲームの設定の「グローバル変数」の名前 (無い変数は合わない)") std::string variable;
    RM_PROPERTY(Edit, Label="比べ方") DialogCompare compare = DialogCompare::Equal;
    RM_PROPERTY(Edit, Label="値", Tooltip="比べる数か文字", ShowIf="compare=Equal|NotEqual|Less|LessOrEqual|Greater|GreaterOrEqual") std::string value;
};

RM_STRUCT(Label="話す人")
struct DialogSpeaker {
    RM_PROPERTY(Edit, Label="記号", Tooltip="行の「話す人」がこの記号で名指します (rim のように)") std::string id;
    RM_PROPERTY(Edit, Label="名前") std::vector<game_ui::TextInLanguage> name;
    RM_PROPERTY(Edit, Label="顔", Tooltip="会話の窓の「顔の画像」に出します (空: 顔なし)", AssetKind="image") AssetRef face;
};

RM_STRUCT(Label="選択肢")
struct DialogOption {
    RM_PROPERTY(Edit, Label="文") std::vector<game_ui::TextInLanguage> text;
    RM_PROPERTY(Edit, Label="行き先の印", Tooltip="選んだら、この名前の「印」の行へ (空: 次の行)") std::string to;
    RM_PROPERTY(Edit, Label="条件を使う", Tooltip="合うときだけ選択肢を出します") bool useCondition = false;
    RM_PROPERTY(Edit, Label="条件", ShowIf="useCondition") DialogCondition condition;
};

RM_STRUCT(Label="会話の行")
struct DialogLine {
    RM_PROPERTY(Edit, Label="種類") DialogLineKind kind = DialogLineKind::Say;
    RM_PROPERTY(Edit, Label="話す人", Tooltip="話す人の記号 (空: 名前なし)", ShowIf="kind=Say") std::string speaker;
    RM_PROPERTY(Edit, Label="文", Tooltip="{名前} はグローバル変数の値。@キー と書くとゲームの文字の表の文", ShowIf="kind=Say")
    std::vector<game_ui::TextInLanguage> text;
    RM_PROPERTY(Edit, Label="顔", Tooltip="空: 話す人の顔", AssetKind="image", ShowIf="kind=Say") AssetRef face;
    RM_PROPERTY(Edit, Label="選択肢", ShowIf="kind=Choice") std::vector<DialogOption> options;
    RM_PROPERTY(Edit, Label="条件", ShowIf="kind=If") DialogCondition condition;
    RM_PROPERTY(Edit, Label="行き先の印", ShowIf="kind=If|Jump") std::string to;
    RM_PROPERTY(Edit, Label="印の名前", ShowIf="kind=Mark") std::string mark;
    RM_PROPERTY(Edit, Label="変数", Tooltip="ゲームの設定の「グローバル変数」の名前", ShowIf="kind=Set") std::string variable;
    RM_PROPERTY(Edit, Label="変え方", Tooltip="文字の変数は「入れる」で「文字」を入れます", ShowIf="kind=Set") game_ui::UiVariableChange change = game_ui::UiVariableChange::Set;
    RM_PROPERTY(Edit, Label="数", ShowIf="kind=Set|Event") float amount = 1;
    RM_PROPERTY(Edit, Label="イベントの名前", Tooltip="スクリプトの OnEvent に届く名前 (e.Is(\"…\"))", ShowIf="kind=Event") std::string event;
    RM_PROPERTY(Edit, Label="文字", Tooltip="変数を変える: 文字の変数に入れる文字。イベント: e.text", ShowIf="kind=Set|Event") std::string value;
};

RM_STRUCT(Label="会話")
struct Dialog {
    RM_PROPERTY(Edit, Label="話す人") std::vector<DialogSpeaker> speakers;
    RM_PROPERTY(Edit, Label="行") std::vector<DialogLine> lines;
};

// ファイルの形 (kind と format を付けた物)。アセットのパネルでファイルを選ぶと、インスペクターにこの欄が出る (顔の画像はここで選ぶ)。
RM_STRUCT(Label="会話のファイル")
struct DialogFile {
    RM_PROPERTY() std::string kind;
    RM_PROPERTY() int format = 1;
    RM_PROPERTY(Edit, Label="話す人") std::vector<DialogSpeaker> speakers;
    RM_PROPERTY(Edit, Label="行", Tooltip="上から順に実行します (パネル「会話」で書くと楽です)") std::vector<DialogLine> lines;
};

std::optional<Dialog> ReadDialog(std::string_view bytes, std::string* error = nullptr, reflect::Unknowns* unknowns = nullptr);
std::string WriteDialog(const Dialog& dialog, const reflect::Unknowns* unknowns = nullptr);

// 話す人 (記号で。無い: null)。
const DialogSpeaker* FindSpeaker(const Dialog& d, std::string_view id);
// 「印」の行の番号 (無い: -1)。
int FindMark(const Dialog& d, std::string_view name);
// 条件が合うか (変数が無い・型が合わない: false)。
bool TestCondition(const DialogCondition& c, const game_production::GlobalStore* globals);

// 出す文: 今の言語 (無ければ一覧の順の言語) の文。`@キー` なら文字の表のその文 (無い: キーのまま)。{名前} にグローバル変数の値。
std::string DialogText(std::span<const game_ui::TextInLanguage> texts, std::string_view lang, const game_ui::TextBook* book,
                       const game_production::GlobalStore* globals);

// 進めた先で止まった所。
enum class DialogStopKind { Say, Choice, End };
struct DialogStop {
    DialogStopKind kind = DialogStopKind::End;
    int line = -1;             // 止まった行 (話す・選ぶ)。終わり: -1
    std::vector<int> options;  // 選ぶ: 出す選択肢の番号 (条件の合う物。全部合わない: 次の行へ進んで止まらない)
};
// 行 `from` から、話す・選ぶ・終わるに着くまで実行する。もし・変数・印・飛ぶはここで実行し、イベントの行は `events` に順に足す
// (送るのは呼ぶ側)。変数を変えられない・印が無いなどは `warnings` に (日本語)。`globals` が null: 変数は無い物として。
DialogStop RunDialog(const Dialog& d, int from, game_production::GlobalStore* globals, std::vector<int>* events = nullptr,
                     std::vector<std::string>* warnings = nullptr);
// 選ぶの行 `line` で選択肢 `option` を選んだあと、続ける行 (行き先の印の次。空・無い印: 選ぶの次の行)。
int AfterChoice(const Dialog& d, int line, int option, std::vector<std::string>* warnings = nullptr);

// UTF-8 の文字の数 (ユーザーが数えるとおり。文字送りの `UiText::visible`)。
int CountChars(std::string_view utf8);

}  // namespace rm::game_dialog
