#pragma once
// イミディエイトモードの UI コンテキスト (核の UI の土台)。
//
// 画面のコードは、何かが変わるたび (入力、リサイズ、タイマー) にもう一度走らせる。
// ユーザーが何もしていない間は、何も描き直さない。ウィジェットは、ハッシュした
// 文字列の ID (ID スタックつき) で見分け、グローバルなスロット番号は決して使わない -
// 前のエンジンの、番号つきのスライダースロットは衝突した (バグ #17)。
//
// オーバーレイ (ポップアップメニュー、ダイアログ) は、入力を止めた土台の画面を描き、
// そのあとで、入力を有効にしてオーバーレイを上に描くことで動く。土台の入力を止め忘れた画面でも、
// 開いているポップアップの下は BlockInputUnder が守る (下のボタンがクリックを受けない)。

#include "ui/Painter.h"
#include "ui/TextEdit.h"
#include "ui/Types.h"

#include <atomic>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rm::ui {

using Id = uint64_t;

class Context {
public:
    Context() = default;
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;
    ~Context() {
        if (countedTyping_) typing_.fetch_sub(1, std::memory_order_relaxed);
    }

    // このアプリのどれかのウィンドウで、テキスト欄に打っている (前のフレームの終わりで)。
    // エディターの中で遊んでいるゲームは、その間のキーを読まない (インスペクターで打った文字でプレイヤーが動かない)。
    static bool AnyTyping() { return typing_.load(std::memory_order_relaxed) > 0; }

    void BeginFrame(Painter* painter, const Input* input, Rect viewport, double timeSec);
    void EndFrame();

    Painter& P() { return *painter_; }
    const Input& In() const { return *in_; }
    const Rect& Viewport() const { return viewport_; }
    // このウィンドウがある画面 (モニターの作業領域。タスクバーを除く) を、このウィンドウの DIP の座標で
    // (季節の絵: 画面の右下に置く物は、ウィンドウが画面の右端まで無いと見えない)。知らないときは Viewport。
    const Rect& Screen() const { return screen_; }
    void SetScreen(const Rect& r) { screen_ = r; }
    double Time() const { return time_; }

    // --- ID ---
    Id MakeId(std::string_view s) const;
    void PushId(std::string_view s);
    void PushId(uint64_t n);
    void PopId();

    // --- 入力の制御 (オーバーレイ) ---
    void SetInputEnabled(bool on) { inputEnabled_ = on; }
    bool InputEnabled() const { return inputEnabled_; }

    // 開いているポップアップ (ドロップダウンのリスト・メニュー) の箱。次のフレームでは、その中のマウスは
    // ポップアップの外のウィジェットに届かない (IsHovered / MousePressed が false)。ポップアップは土台の
    // 画面より後に描くので、そのフレームの箱はまだ分からない: 前のフレームのものを使う。速いクリック
    // (1 フレームで押して離す) で、リストの項目と、その下のボタンの両方が押されていた (2026-12-07)。
    // ポップアップの中身は BeginPopup と EndPopup の間で描く (その間はふさがない)。
    void BlockInputUnder(const Rect& r) { blockNext_.push_back(r); }
    void BeginPopup() { ++popupDepth_; }
    void EndPopup() {
        if (popupDepth_ > 0) --popupDepth_;
    }
    // マウスが、前のフレームで開いていたポップアップの上にあり、今はそのポップアップの外を描いている。
    bool UnderPopup() const;

    // これらはすべて、入力が止まっている間は false を返す。
    bool IsHovered(const Rect& r) const;
    bool MousePressed(Mouse b = Mouse::Left) const { return inputEnabled_ && !UnderPopup() && in_->pressed[static_cast<int>(b)]; }
    bool MouseReleased(Mouse b = Mouse::Left) const { return inputEnabled_ && in_->released[static_cast<int>(b)]; }
    // 修飾キーは完全一致: KeyPressed(Key::S, true) は Ctrl+S で、Ctrl+Shift+S ではない。
    bool KeyPressed(Key k, bool ctrl = false, bool shift = false) const;
    // 今押されている (例: カメラを飛ばしている間の W)。入力が止まっている間は false。
    bool KeyDown(Key k) const { return inputEnabled_ && k != Key::None && k < Key::Count && in_->keyDown[static_cast<int>(k)]; }

    // --- クリックできるものの挙動 ---
    struct ButtonResult {
        bool hovered = false;
        bool held = false;
        bool clicked = false;        // 同じ項目の上で左ボタンを押して離した
        bool doubleClicked = false;  // 2 回目の押下で報告する
        bool rightClicked = false;
    };
    ButtonResult ButtonBehavior(Id id, const Rect& r);
    Id Active() const { return active_; }

    // --- キーボードフォーカス / テキスト入力 ---
    Id Focused() const { return focused_; }
    void FocusText(Id id, std::wstring text, bool selectAll);
    void ClearFocus();
    // フォーカスが与えられたフレームの間は true。ダイアログを開いたクリックが、同じフレームで
    // 最初の欄にフォーカスを与えても、「欄の外をクリックした」と数えてはいけない。
    bool FocusIsNew() const { return focusFrame_ == frame_; }
    TextEdit& FocusedEdit() { return edit_; }
    void MarkFocusAlive() { focusAlive_ = true; }
    void SetTextInput(const Rect& caret);
    bool WantsTextInput() const { return wantsText_; }
    const Rect& CaretRect() const { return caretRect_; }
    void ResetCaretBlink() { caretReset_ = time_; }
    bool CaretVisible() const;

    // --- クリップ (ホバーも制限する) ---
    void PushClip(const Rect& r);
    void PopClip();
    const Rect& CurrentClip() const { return clips_.back(); }
    // id とクリップのスタックの深さと、それをその深さに戻すこと (push して pop しなかった部分 -
    // 自分の早期 return - があると、あとの部分すべての id とホバーが変わってしまう)。
    size_t IdDepth() const { return idStack_.size(); }
    size_t ClipDepth() const { return clips_.size(); }
    void RestoreDepths(size_t ids, size_t clips);

    // --- ウィジェットごとの小さな状態 (スクロール位置など) ---
    float& FloatState(Id id, float init = 0.f);

    // --- フレームの要求 ---
    void RequestRedraw() { redraw_ = true; }
    bool RedrawRequested() const { return redraw_; }
    // 何かが自分で動いている (キーを押している間に飛ぶカメラ): 次のフレームをできるだけ早く描く。
    // 毎フレーム求められている間ずっと。これが無いと、画面は入力があったときだけ描く。
    void RequestAnimation() { animate_ = true; }
    bool AnimationRequested() const { return animate_; }
    // ゆっくり動き続ける物 (テーマの動く絵): 約 `seconds` 秒あとに次のフレームを描く (入力が無くても)。
    // RequestAnimation と違い、ウィンドウはタイマーで待つ (30 fps くらいでよい物向け)。最小化中・隠れている間・
    // ほかのアプリが前にいる間は、ウィンドウが止める。毎フレーム求める (求めないフレームの後は止まる)。
    void RequestFrameAfter(double seconds) {
        if (seconds > 0 && (frameAfter_ <= 0 || seconds < frameAfter_)) frameAfter_ = seconds;
    }
    double FrameAfterRequested() const { return frameAfter_; }  // 0 = 求められていない
    // 回り続ける / 滑り続けるもの (カメラ) をドラッグしている間: カーソルを隠してドラッグを始めた所に
    // 留めるので、画面の端で止まらない。In().mouseDX / mouseDY がマウスの動いた量を伝える。
    // ドラッグ中は毎フレーム求める。求められなくなったら、カーソルは戻る。
    void LockMouse() { lockMouse_ = true; }
    bool MouseLockRequested() const { return lockMouse_; }
    void SetCursor(Cursor c) { cursor_ = c; }
    Cursor GetCursor() const { return cursor_; }

    // --- "…" で切れた文字の全文 (2026-12-07 ROADMAP 16) ---
    // Painter::Text が 1 行の文字を "…" で切って描き、マウスがその上にあった (IsHovered: 入力が止まっている間・
    // ポップアップの下では数えない): その全文 (このフレームで最後に描いたもの)。無ければ空。窓がフレームの最後に、
    // ほかの札が出ていなければ札で出す。
    const std::wstring& CutTextHovered() const { return cutHovered_; }
    // このフレームに札を出した (札を出す関数が呼ぶ): 切れた文字の札は重ねて出さない。
    void NoteTooltip() { tooltipShown_ = true; }
    bool TooltipShown() const { return tooltipShown_; }

    // フレームの最後、ほかのすべてのあとに、求めたパネルのクリップなしで描く
    // (パネルの中のドロップダウンリストが、パネルの縁で切られてはいけない)。
    void AddOverlay(std::function<void()> fn) { overlays_.push_back(std::move(fn)); }
    void RunOverlays();

    // ウィンドウ (プラットフォームのコード) が設定し、テキスト欄が使う。
    std::function<std::wstring()> getClipboardText;
    std::function<void(const std::wstring&)> setClipboardText;

private:
    inline static std::atomic<int> typing_{0};  // 打っているウィンドウの数
    bool countedTyping_ = false;
    Painter* painter_ = nullptr;
    const Input* in_ = nullptr;
    Rect viewport_;
    Rect screen_;
    double time_ = 0;

    std::vector<Id> idStack_;
    std::vector<Rect> clips_;
    bool inputEnabled_ = true;
    std::vector<Rect> blocked_;    // 前のフレームで開いていたポップアップの箱 (このフレームでふさぐ)
    std::vector<Rect> blockNext_;  // このフレームで開いているポップアップの箱 (次のフレームでふさぐ)
    int popupDepth_ = 0;

    Id active_ = 0;
    Id focused_ = 0;
    uint64_t frame_ = 0;
    uint64_t focusFrame_ = ~0ull;
    bool focusAlive_ = false;
    TextEdit edit_;
    bool textInputThisFrame_ = false;
    bool wantsText_ = false;
    Rect caretRect_;
    double caretReset_ = 0;

    std::unordered_map<Id, float> floats_;
    std::vector<std::function<void()>> overlays_;
    std::wstring cutHovered_;
    bool tooltipShown_ = false;
    bool redraw_ = false;
    bool animate_ = false;
    double frameAfter_ = 0;
    bool lockMouse_ = false;
    Cursor cursor_ = Cursor::Arrow;
};

}  // namespace rm::ui
