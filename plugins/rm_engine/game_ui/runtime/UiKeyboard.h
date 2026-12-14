#pragma once
// ゲーム UI - 画面のキーボード (UiScreenKeyboard) の純粋な計算。描画もファイルも扱わない: UI サービスが
// これでパッド・マウスの操作を入力欄に打つ物 (ui::TypedText) にし、描く方 (UiRenderer) はこれでキーの箱を
// 決める (描いた所がそのまま押せる所)。tests/TestGameUi.cpp でテストする。
//
//   ページ   かな (50 音の並び・濁点・半濁点・小さい字) / カナ / 英字と数字 (Shift で大文字) / 記号。
//            どのページも下の行に ページの切り替え・空白・(複数行なら改行)・◀ ▶・消す・決定
//   読み     かな・カナのページで打った字は、すぐ欄に入れず「読み」(欄に下線つきで出る: IME の変換中と同じ)
//            にためる。上の列の候補 (読みのまま・カタカナ / ひらがな・漢字) を選ぶか、決定で欄に入る
//   漢字     候補は呼ぶ側がくれる (UI サービス: Windows の辞書。テストは自分の物)

#include "rm_engine/game_ui/runtime/UiLayout.h"
#include "ui/Types.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_ui {

// ページ (UiScreenKeyboard::page)。
enum class UiKeyPage : int { Hiragana = 0, Katakana = 1, Latin = 2, Symbols = 3 };

enum class UiKeyKind : uint8_t {
    Char,        // 文字を打つ (text)
    Page,        // ページを替える (page)
    Shift,       // 英字の大文字 / 小文字
    Dakuten,     // ゛ (前の字に付ける / 外す)
    Handakuten,  // ゜
    Small,       // 小さい字 (ぁ っ ゃ …)
    Space,
    Newline,     // 複数行の欄だけ
    Left,
    Right,
    Backspace,
    Submit,      // 決定 (読みがあれば読みを入れる。無ければ欄の Enter)
};

inline constexpr int kKeyboardColumns = 12;

struct UiKey {
    UiKeyKind kind = UiKeyKind::Char;
    std::wstring text;  // 打つ字 (Char) / 描く名前
    int row = 0, col = 0, span = 1;  // 12 列の格子の中の所
    UiKeyPage page = UiKeyPage::Hiragana;  // (Page)
};

struct UiKeyboardLayout {
    std::vector<UiKey> keys;
    int rows = 0;  // 行の数 (下の機能の行も入れる)
};

// 使うページ (少なくとも 1 つ: 全部オフなら英字と数字)。
std::vector<UiKeyPage> KeyboardPages(const UiScreenKeyboard& k);
// 今のページ (使わないページなら使うページの頭)。
UiKeyPage CurrentPage(const UiScreenKeyboard& k);
// そのページのキーの並び。`caps`: 英字を大文字で。`multiline`: 改行のキーを出す。
UiKeyboardLayout KeyboardLayout(const UiScreenKeyboard& k, UiKeyPage page, bool caps, bool multiline);
// 今の並び (今のページ・大文字・打っている欄が複数行か: k の物)。
UiKeyboardLayout KeyboardLayoutNow(const UiScreenKeyboard& k);

// キーと候補の列の箱 (そのものの単位。`box` はその箱)。候補の列は上、キーはその下。
struct UiKeyboardBoxes {
    UiBox strip;              // 候補の列
    std::vector<UiBox> keys;  // layout.keys と同じ順
    float cell = 0;           // 1 マスの高さ (文字の大きさの元)
};
UiKeyboardBoxes KeyboardBoxes(const UiScreenKeyboard& k, const UiKeyboardLayout& l, const UiBox& box);
// 候補の列に見せる候補 (番号と箱)。選んでいる候補が見えるように、頭から見せる所をずらす。
struct UiCandidateBox {
    int index = 0;
    UiBox box;
};
std::vector<UiCandidateBox> CandidateBoxes(const std::vector<std::wstring>& candidates, const UiBox& strip, int selected);

// 行 `row` の、列 `col` にあるキー (無ければその行で一番近いキー)。-1: その行にキーが無い。
int KeyAt(const UiKeyboardLayout& l, int row, int col);
// 点 `p` (そのものの単位) のキー (-1: 無い) / 候補 (-1: 無い)。
int KeyHit(const UiKeyboardBoxes& b, Vec2 p);
int CandidateHit(const std::vector<UiCandidateBox>& c, Vec2 p);

// かなに ゛ ゜ 小 を付けた / 外した字 (付けられない字はそのまま)。カタカナも。
wchar_t KanaModify(wchar_t c, UiKeyKind how);
// ひらがな → カタカナ / カタカナ → ひらがな (ほかの字はそのまま)。
std::wstring ToKatakana(std::wstring_view s);
std::wstring ToHiragana(std::wstring_view s);
// 読みの候補の頭: 読みのまま・カタカナ・ひらがな (同じ物は 1 つ)。辞書の候補はこの後ろに足す。
std::vector<std::wstring> ReadingCandidates(std::wstring_view reading);

// 1 フレームの操作 (パッドの向き・決定・戻る、マウスで押したキー / 候補)。
struct UiKeyboardInput {
    int dx = 0, dy = 0;
    bool submit = false;  // UISubmit: 選んでいるキー / 候補を押す
    bool cancel = false;  // UICancel: 1 字消す (消す物が無ければ打つのをやめる)
    int key = -1;         // マウスで押したキー (layout.keys の番号)
    int candidate = -1;   // マウスで押した候補
};
struct UiKeyboardResult {
    ui::TypedText typed;  // 入力欄に打つ物 (TypeInto へ。imeComposition は読み)
    bool stop = false;    // 打つのをやめる (消す物が無いときの戻る)
};
// `k` (ページ・選んでいる所・読み・候補) を進め、入力欄に打つ物を返す。`text` / `caret`: 入力欄の今の文字と
// カーソル (読みが無いときの ゛ ゜ 小 は、カーソルの前の字に付ける)。
UiKeyboardResult StepKeyboard(UiScreenKeyboard& k, const UiKeyboardInput& in, std::wstring_view text, int caret);
// 読み (ひらがな) の漢字の候補をくれるもの (UI サービス: KanaCandidates。まだなら nullopt)。
using UiConverter = std::function<std::optional<std::vector<std::wstring>>(const std::wstring& reading)>;
// 辞書の候補が来ていれば読みの候補の後ろに足す (同じ物は 1 つ)。足したら true。
bool AddConverted(UiScreenKeyboard& k, const UiConverter& convert);

}  // namespace rm::game_ui
