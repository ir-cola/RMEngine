#pragma once
// ゲーム UI - 入力の部品 (入力欄・スライダー・トグル・スクロール) の純粋な計算。描画もファイルも
// 扱わない: UI サービス (UiService) が毎フレームこれで値を変え、描く方 (UiRenderer) はこれで描く場所を
// 決める。だから描いた所がそのまま触れる所になる (憲法 3)。tests/TestGameUi.cpp でテストする。
//
//   入力欄     1 フレームの打鍵 (ui::TypedText) を文字に (TypeInto: 文字の種類・最大の文字数・選択・
//              コピーと貼り付け・Enter と Esc・複数行)。描く文字 (InputView: パスワードの ●・IME の変換中・案内)。
//              並べた行 (UiTextLines: クリックの所・↑ ↓・カーソルを見せる)
//   スライダー 値を最小..最大と刻みに合わせる・マウスの所の値・キーの 1 歩・溝とつまみの箱
//   トグル     印 (チェックの箱 / スイッチ) の箱
//   スクロール 動かせる範囲 (子の箱を合わせた中身と枠から)・選んだ物を見せる・スクロールバー

#include "rm_engine/game_ui/runtime/UiLayout.h"
#include "ui/Types.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rm::game_ui {

// --- 入力欄 -----------------------------------------------------------------------------------
// 見える文字の数 (UTF-16 のサロゲートペアは 1 文字)。
size_t CountChars(std::wstring_view s);
// `typed` のうち `content` が入れてよい文字だけ (整数・数・英字と数字では、全角の英数字を半角にする。
// 整数・数では「ー」「。」も - と . に)。
// `before` は入る前の文字 (選択を消した後)、`at` は入る所 (- は先頭だけ、. は 1 つだけ)。
std::wstring FilterTyped(UiInputContent content, std::wstring_view before, size_t at, std::wstring_view typed);

// コピーと貼り付け (UI サービスが Windows のクリップボードをつなぐ。テストは自分のもの)。空なら何もしない。
struct UiClipboard {
    std::function<std::wstring()> get;
    std::function<void(const std::wstring&)> set;
};
struct UiTextLines;  // (下の「入力欄の文字を並べたもの」)
struct UiTypeResult {
    bool changed = false;    // 文字が変わった
    bool submitted = false;  // Enter (打つのをやめる)
    bool cancelled = false;  // Esc (打つのをやめ、文字を打ち始める前に戻す: それは呼ぶ側)
};
// 1 フレームの打鍵を入力欄の文字 `text` (UTF-16) に: キー (← → Home End・Shift で選ぶ・Ctrl で単語、
// Backspace Delete、Ctrl+A / C / X / V、Enter、Esc)、次に打った文字、次に IME の確定した文字。
// `caret` / `anchor` はその UTF-16 の位置 (文字の中に収める)。Enter / Esc の後のキーは見ない。
// 複数行の欄: Shift+Enter は改行、↑ ↓ は行を移り (`lines`: 並べた物。null なら改行で分けた行)、Home End は
// その行の始まりと終わり (Ctrl で全体)。`goalX` (null 可) は ↑ ↓ で保つ横の所 (ほかのキーで -1 に戻す)。
UiTypeResult TypeInto(std::wstring& text, int& caret, int& anchor, const UiInputField& field, const ui::TypedText& typed,
                      const UiClipboard& clip = {}, const UiTextLines* lines = nullptr, float* goalX = nullptr);

// 入力欄に描く文字と、その中の位置 (どれも `shown` の UTF-16 の位置)。打っていない空の欄は案内。
struct UiInputView {
    std::wstring shown;
    bool placeholder = false;
    uint32_t caret = 0;
    uint32_t selStart = 0, selEnd = 0;       // 選んでいる所 (同じなら無し)
    uint32_t compStart = 0, compLength = 0;  // IME で変換中の所 (下線)
};
// `placeholder`: 案内に出す文 (文字の表から引いた物。null: 欄の「空のときの案内」)。
UiInputView InputView(const UiInputField& f, const std::string* placeholder = nullptr);

// 複数行の欄か (パスワードは 1 行のまま)。
bool InputMultiline(const UiInputField& f);
// `shown` (InputView) の位置 `at` を、欄の文字 (text を UTF-16 にした物) の位置に (パスワードの ● は見える 1 文字)。
int ShownToText(const UiInputField& f, std::wstring_view text, uint32_t at);

// 入力欄の文字を並べたもの。描く方 (UiRenderer) が DirectWrite で並べた物を写し、UI サービスがクリック・
// ↑ ↓・Home End・カーソルを見せる所に使う (描いた所がそのまま触れる所)。位置は InputView の shown の
// UTF-16 の位置、長さはそのものの単位で、文字の並びの左上から。
struct UiTextLine {
    uint32_t start = 0, end = 0;  // この行の文字 (end は改行を除いた終わり。折り返しは次の行の start と同じ)
    float top = 0, height = 0;
    std::vector<float> xs;        // 位置 start..end の x (end - start + 1 個)
};
struct UiTextLines {
    std::wstring shown;            // 並べた文字 (今の文字と違えば古い: 使わない)
    std::vector<UiTextLine> lines;  // 少なくとも 1 行
    Vec2 size{0, 0};               // 並べた大きさ (幅は右の空白も入れる)
};
// 1 文字 `charWidth`・1 行 `lineHeight` で並べたもの (改行だけで行を分ける。テストと、描く前の ↑ ↓)。
UiTextLines MonoLines(std::wstring_view shown, float charWidth, float lineHeight);
// 位置 `at` のある行 (折り返しの所は次の行の始まり)。
size_t LineOf(const UiTextLines& l, uint32_t at);
// 点 `p` (並びの単位) に一番近い位置。
uint32_t LinesHit(const UiTextLines& l, Vec2 p);
// 位置 `at` のカーソル (x, 上, 幅 0, 高さ)。
UiBox CaretBox(const UiTextLines& l, uint32_t at);
// ↑ ↓ (`lines` 行。+ は下へ): 同じ横の所 (`goalX`。負なら今の所で、それを入れて返す) に一番近い位置。
// 一番上 / 下から先へは行の始まり / 終わり。
uint32_t LinesMove(const UiTextLines& l, uint32_t at, int lines, float& goalX);
uint32_t LineHome(const UiTextLines& l, uint32_t at);
uint32_t LineEnd(const UiTextLines& l, uint32_t at);

// 入力欄の中で文字を並べる所 (箱の単位): 余白の内側 `inner` と、並びの左上 `origin` (動かした分も入れた)。
struct UiInputPlace {
    UiBox inner;
    Vec2 origin{0, 0};
};
UiBox InputInner(const UiInputField& f, const UiBox& box);
// 動かせる所に収めた scroll (1 行は横、複数行は縦。入るなら 0)。
Vec2 ClampInputScroll(const UiInputField& f, const UiBox& inner, const UiTextLines& l, Vec2 scroll);
// カーソル `caret` (shown の位置) が見えるように動かした scroll (見えていればそのまま)。
Vec2 FollowCaret(const UiInputField& f, const UiBox& inner, const UiTextLines& l, uint32_t caret, Vec2 scroll);
UiInputPlace InputPlace(const UiInputField& f, UiAlignX alignX, UiAlignY alignY, const UiBox& box, const UiTextLines& l, Vec2 scroll);

// 描いた入力欄の文字の並び (エンティティごと)。描く方がゲームの動く間に書き、UI サービスが次のフレームに
// 読む (shown が今の文字と同じときだけ使う)。ForgetDrawnLines は Play の始めと終わり。
void PutDrawnLines(int entity, UiTextLines lines);
std::optional<UiTextLines> DrawnLines(int entity);
void ForgetDrawnLines();

// --- スライダー -------------------------------------------------------------------------------
// `v` を最小..最大 (逆でもよい) に収め、刻みに合わせたもの。
float SliderSnap(const UiSlider& s, float v);
// 今の値の、伸びる向きの始まりからの割合 0..1。
float SliderFraction(const UiSlider& s);
bool SliderVertical(const UiSlider& s);
// 溝 (地)・中身・つまみ (どれもそのものの単位。`box` はその箱)。つまみの真ん中は溝の端から端まで動く。
UiBox SliderTrack(const UiSlider& s, const UiBox& box);
UiBox SliderFill(const UiSlider& s, const UiBox& box);
UiBox SliderHandle(const UiSlider& s, const UiBox& box);
// 点 `p` (そのものの単位) の所の値 (刻みに合わせる)。
float SliderAt(const UiSlider& s, const UiBox& box, Vec2 p);
// キー / パッドの向き (dx, dy: 画面 Y は下向き) がこのスライダーを動かすなら +1 (最大へ) / -1、
// 動かさない (選択がほかへ移る) なら 0。
int SliderKey(const UiSlider& s, int dx, int dy);
// キー 1 回分を `dir` (+1 最大へ / -1) へ動かした値。
float SliderNudge(const UiSlider& s, int dir);

// --- トグル -----------------------------------------------------------------------------------
// 印 (チェックの箱 / スイッチの溝) の箱: 枠の左、縦は真ん中 (そのものの単位)。
UiBox ToggleMark(const UiToggle& t, const UiBox& box);
// 見えているオンの量 0..1 (UI サービスが寄せている途中のもの。まだ無ければ on のとおり)。
float ToggleShown(const UiToggle& t);

// --- スクロール -------------------------------------------------------------------------------
// どれだけ動かせるか (offset の範囲)。動かない向きは 0..0。
struct UiScrollRange {
    Vec2 low{0, 0}, high{0, 0};
};
// 枠 `view` と、子の箱を合わせた中身 `content` (どちらも枠の親の単位: 動かす前)。
UiScrollRange ScrollRange(const UiScroll& s, const UiBox& view, const UiBox& content);
Vec2 ClampScroll(Vec2 offset, const UiScrollRange& r);
// `item` (中身の単位: 動かす前) が枠の中に見えるように動かした offset (見えていればそのまま)。
Vec2 ScrollToShow(Vec2 offset, const UiBox& view, const UiBox& item, const UiScrollRange& r);
// スクロールバー (枠の単位): 縦は右の縁、横は下の縁。動かせない向き / 出さないときは shown が false。
struct UiScrollBar {
    bool shown = false;
    UiBox track, thumb;
};
UiScrollBar ScrollBar(const UiScroll& s, const UiBox& view, const UiBox& content, Vec2 offset, bool vertical);
// つまみを `moved` (枠の単位) だけ動かしたときの offset の動き。
float ThumbDrag(const UiScrollBar& bar, float moved, float low, float high, bool vertical);
// つかんで動かしている間の速さ (offset の単位 / 秒): このフレームに `moved` 動いた。直前の 0.05 秒ほどの
// 動きに寄せる (止めてから離すと 0 に近い)。
Vec2 TrackFling(Vec2 velocity, Vec2 moved, float dt);
// 離した後の惰性の 1 フレーム: offset を速さで進め、速さを `friction` で減らす。端に着いた向きと、遅く
// なった (kCoastStop 未満) 速さは 0。範囲に収めた offset を返す。
inline constexpr float kCoastStop = 8.f;    // これより遅い惰性は止める (DIP / 秒)
inline constexpr float kFlingMin = 60.f;    // 離したときこれより遅ければ投げない
Vec2 Coast(Vec2 offset, Vec2& velocity, float friction, const UiScrollRange& r, float dt);

}  // namespace rm::game_ui
