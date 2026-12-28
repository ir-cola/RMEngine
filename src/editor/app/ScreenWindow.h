#pragma once
// 1 つの画面 (Hub かエディター) を出す、1 つのトップレベルウィンドウ。
// 入力を集め、イミディエイトモードの UI を動かし、表示する - 何か変わったときだけ。
//
// フレームの流れ:  入力メッセージ -> Invalidate -> WM_PAINT -> RunFrame (OnFrame + 描画 + Present)
//                   サイズ変更    -> WM_SIZE の中で直接 RunFrame (ドラッグ中に絵が固まらない)
// ユーザーが何もしない間は何も動かない (CPU 0%)。フォーカスのある欄のカーソル点滅タイマーと、
// 動くテーマの絵 (Context::RequestFrameAfter: 約 30 fps のタイマー。最小化中・ほかのアプリが前にいる間は止める) は別。

#include "platform/Gfx.h"
#include "platform/PenInput.h"
#include "platform/Window.h"
#include "ui/Context.h"
#include "ui/PenRouter.h"

#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace rm::editor {

class App;

class ScreenWindow : public platform::WindowListener {
public:
    // プロファイラ (base/Profiler) にとってのこのウィンドウ: Main はフレームを区切る (エディター)、
    // Other は今のフレームに含める (外へ出したパネル)、Hidden は計らない (ソフトのツールの窓: デバッグ)。
    enum class ProfileRole { Main, Other, Hidden };
    explicit ScreenWindow(App& app);
    ~ScreenWindow() override;
    ScreenWindow(const ScreenWindow&) = delete;
    ScreenWindow& operator=(const ScreenWindow&) = delete;

    // スワップチェーンを放してウィンドウを壊す。2 回呼んでも安全。
    virtual void Close();

    HWND Hwnd() const { return window_.Handle(); }
    void Invalidate();
    // あとでメッセージループから fn を走らせる (描画の外で)。モーダルな OS のダイアログを開く
    // 処理には必ずこれを使う。そういうダイアログは自分でメッセージループを回すので、
    // フレームに入り直してしまう。
    void Defer(std::function<void()> fn);
    // 確かめる道具用: 次のフレームの絵を PNG に残す。
    void ShootNext(std::filesystem::path png) {
        shot_ = std::move(png);
        Invalidate();
    }
    void SetTitle(std::wstring_view title) { window_.SetTitle(title); }
    float Scale() const { return window_.Scale(); }
    const ui::Context& UiContext() const { return ctx_; }
    // 色のテーマか言語が変わった: タイトルバーもそれに合わせ、全部をもう一度描く。
    virtual void OnLookChanged();
    // GPU を作り直せないとき: 画面の作業を保存する (あれば。nullopt: 保存する物はない。
    // true / false: 保存できた / できなかった)。
    virtual std::optional<bool> SaveWork() { return std::nullopt; }

protected:
    bool CreateScreenWindow(const platform::WindowDesc& desc, int showCmd);
    // `seconds` 秒あとに描き直す。タイマー (WM_TIMER) に加えて、ほかのウィンドウのフレームのついでにも見る:
    // WM_TIMER はメッセージの中で一番あとなので、ほかのウィンドウが毎フレーム描いている間 (Play 中のエディター)
    // は届かない (2026-12-03: 1/30 秒ごとのデバッグの窓が、Play 中は 1 秒に 7 回しか描かれなかった)。
    void RedrawAfter(double seconds);

    virtual void OnCreated() {}
    virtual void OnFrame(ui::Context& c, float width, float height) = 0;
    virtual ProfileRole Profiled() const { return ProfileRole::Other; }
    virtual void OnCloseRequested() = 0;  // タイトルバーの X / Alt+F4
    // Windows がシャットダウン / サインアウトする (WM_QUERYENDSESSION)。false = 今はだめ (未保存の
    // 変更: 画面がユーザーに尋ねる。理由は Windows の「アプリがシャットダウンを妨げています」画面に出る)。
    virtual bool OnQueryEndSession() { return true; }
    // どのみち終わる (WM_ENDSESSION): もう何も尋ねられない - 残せる物を、急いで残す。
    virtual void OnEndSession() {}
    // 画面のウィンドウ自身が扱わないメッセージ (WM_MOVING など)。DefWindowProc はそのあと走る。
    // 画面が SetTimer(Hwnd(), id, ...) で設定したタイマー (id は 100 から。1 はカーソルの点滅)。
    virtual void OnTimer(UINT_PTR id) { (void)id; }
    // GPU のデバイスが作り直された (失われていた): 画面が持つ Direct2D の物 (ビットマップなど) は
    // ここで作り直す。スワップチェーンとペインターはもう新しい。
    virtual void OnDeviceChanged() {}
    // 画面のウィンドウが見る前の、すべてのメッセージ: ここで答えるなら true (と `result`)
    // (形を変えたウィンドウの WM_NCHITTEST / WM_NCCALCSIZE)。
    virtual bool OnWindowMessage(UINT msg, WPARAM wp, LPARAM lp, LRESULT& result) {
        (void)msg;
        (void)wp;
        (void)lp;
        (void)result;
        return false;
    }
    virtual void OnOtherMessage(UINT msg, WPARAM wp, LPARAM lp) {
        (void)msg;
        (void)wp;
        (void)lp;
    }

    App& app_;
    platform::Window window_;
    platform::SwapTarget target_;
    ui::Painter painter_;
    ui::Context ctx_;
    ui::Input input_;       // メッセージが運んでくる物を、次のフレームが取るまで集めておく
    ui::Input frameInput_;  // 描いているフレームが見る物 (開始時に input_ から取る)

private:
    LRESULT OnMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, bool& handled) override;
    void RunFrame();
    void OnInput();
    void MouseButton(int button, LPARAM lp, bool down, bool doubleClick);
    void UpdateMouse(LPARAM lp);
    void MouseMoved(LPARAM lp);
    // WM_POINTER* (ペン): 位置・ボタン・点をペンから作る (Windows にマウスへ変えさせない)。ペンでなければ false
    // (タッチ: Windows に任せる)。docs/PAINT.md 6 章
    bool PenPointer(UINT msg, WPARAM wp);
    void PenButton(const ui::PenRouter::ButtonChange& change);  // ペンで押した / 離した (キャプチャー・IME・ダブルクリック)
    void AddMouseSample();       // マウスの動き・押下を input_.pen へ (筆圧は WinTab から、無ければ 1)
    bool MouseFromPen() const;   // このマウスのメッセージは使わない (ペンが近い・ペンから作られた)
    void UpdateMouseLock();
    void UpdateModifiers();
    void UpdateIme();
    void RunDeferred();
    void ScheduleTick(double seconds);  // Context::RequestFrameAfter (0: 止める)
    void RedrawDueOthers();             // ほかのウィンドウで、描き直す時刻を過ぎたものを描き直す (RedrawAfter)
    bool EnsureDevice();  // GPU が使え、このウィンドウの描画が今のデバイスの上にできている

    double dueAt_ = 0;  // この時刻 (platform::NowSeconds) を過ぎたら描き直す (0: 待っていない)
    bool alive_ = false;
    std::filesystem::path shot_;  // ShootNext
    bool inFrame_ = false;
    bool hiddenFramePosted_ = false;  // 見えない窓 (計る) の次のフレームを頼んである
    bool trackingMouse_ = false;
    bool imeOn_ = true;
    bool caretTimer_ = false;
    bool tickTimer_ = false;
    bool mouseLocked_ = false;      // Context::LockMouse: 隠して、固定位置に留める
    float anchorX_ = 0, anchorY_ = 0;  // クライアント領域の DIP
    int chainedFrames_ = 0;
    bool chainAsked_ = false;  // 前のフレームが続きを頼んだ (このフレームはその続き)
    ui::Cursor cursor_ = ui::Cursor::Arrow;
    std::vector<std::function<void()>> deferred_;
    platform::WinTab wintab_;     // ペンの筆圧 (WinTab)。最初にマウスが動いたときに開く
    bool penFeedbackOff_ = false;  // ペンの長押し = 右クリック などの Windows の動きを切った
    ui::PenRouter pen_;            // ペンとマウスのどちらを点にするか
    uint64_t penDownMs_ = 0;       // 最後にペンで押した時刻 (ダブルクリック)
    float penDownX_ = 0, penDownY_ = 0;
    ui::PressureFrom loggedPressure_ = ui::PressureFrom::None;
    bool pressureLogged_ = false;
};

}  // namespace rm::editor
