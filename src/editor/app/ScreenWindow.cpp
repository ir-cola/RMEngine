#include "editor/app/ScreenWindow.h"

#include "base/Log.h"
#include "base/Profiler.h"
#include "editor/app/App.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "platform/GpuProfiler.h"
#include "platform/Image.h"
#include "platform/Shell.h"

#include <imm.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>

namespace rm::editor {

namespace {

constexpr UINT kWmDeferred = WM_APP + 1;
constexpr UINT_PTR kCaretTimer = 1;
constexpr UINT_PTR kDeviceTimer = 2;  // GPU を作り直せなかった: 少し後にもう一度やってみる
constexpr UINT kDeviceRetryMs = 1000;
constexpr UINT_PTR kTickTimer = 3;  // ゆっくり動く物 (Context::RequestFrameAfter: テーマの動く絵) の次のフレーム
constexpr UINT kWmHiddenFrame = WM_APP + 2;  // 見えない窓の次のフレーム (HiddenForBench)

// 計る (環境変数 RM_BENCH_HIDDEN=1。tools/bench_play.ps1): 窓を見せずに、見えるときと同じように描く (使う人の画面に
// 窓を出さずに Play の重さを計る)。見えない窓には WM_PAINT が来ないので、描き直し (Invalidate) は知らせ
// (kWmHiddenFrame) で次のフレームを描く。
bool HiddenForBench() {
    static const bool on = [] {
        char* v = nullptr;
        size_t len = 0;
        const bool yes = _dupenv_s(&v, &len, "RM_BENCH_HIDDEN") == 0 && v && std::string_view(v) == "1";
        free(v);
        return yes;
    }();
    return on;
}

ui::Key MapKey(WPARAM vk) {
    switch (vk) {
        case VK_LEFT: return ui::Key::Left;
        case VK_RIGHT: return ui::Key::Right;
        case VK_UP: return ui::Key::Up;
        case VK_DOWN: return ui::Key::Down;
        case VK_HOME: return ui::Key::Home;
        case VK_END: return ui::Key::End;
        case VK_PRIOR: return ui::Key::PageUp;
        case VK_NEXT: return ui::Key::PageDown;
        case VK_BACK: return ui::Key::Backspace;
        case VK_DELETE: return ui::Key::Delete;
        case VK_RETURN: return ui::Key::Enter;
        case VK_ESCAPE: return ui::Key::Escape;
        case VK_TAB: return ui::Key::Tab;
        case VK_F1: return ui::Key::F1;
        case VK_F2: return ui::Key::F2;
        case VK_F5: return ui::Key::F5;
        case VK_SPACE: return ui::Key::Space;
        case VK_OEM_4: return ui::Key::BracketLeft;
        case VK_OEM_6: return ui::Key::BracketRight;
        case 'H': return ui::Key::H;
        case 'J': return ui::Key::J;
        case 'M': return ui::Key::M;
        case 'T': return ui::Key::T;
        case 'L': return ui::Key::L;
        case 'A': return ui::Key::A;
        case 'B': return ui::Key::B;
        case 'C': return ui::Key::C;
        case 'G': return ui::Key::G;
        case 'I': return ui::Key::I;
        case 'U': return ui::Key::U;
        case 'D': return ui::Key::D;
        case 'E': return ui::Key::E;
        case 'F': return ui::Key::F;
        case 'Q': return ui::Key::Q;
        case 'R': return ui::Key::R;
        case 'W': return ui::Key::W;
        case 'N': return ui::Key::N;
        case 'O': return ui::Key::O;
        case 'P': return ui::Key::P;
        case 'S': return ui::Key::S;
        case 'V': return ui::Key::V;
        case 'X': return ui::Key::X;
        case 'Y': return ui::Key::Y;
        case 'Z': return ui::Key::Z;
        default: return ui::Key::None;  // VK_PROCESSKEY (IME が食べたキー) も含む
    }
}

std::wstring ReadImeString(HIMC imc, DWORD type) {
    const LONG bytes = ImmGetCompositionStringW(imc, type, nullptr, 0);
    if (bytes <= 0) return {};
    std::wstring s(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
    ImmGetCompositionStringW(imc, type, s.data(), static_cast<DWORD>(bytes));
    return s;
}

LPCWSTR CursorResource(ui::Cursor c) {
    switch (c) {
        case ui::Cursor::Hand: return IDC_HAND;
        case ui::Cursor::IBeam: return IDC_IBEAM;
        case ui::Cursor::SizeWE: return IDC_SIZEWE;
        case ui::Cursor::SizeNS: return IDC_SIZENS;
        default: return IDC_ARROW;
    }
}
HCURSOR CursorHandle(ui::Cursor c) { return c == ui::Cursor::None ? nullptr : LoadCursorW(nullptr, CursorResource(c)); }

}  // namespace

namespace {
// 開いているウィンドウ (UI のスレッドだけが触る): 描き直す時刻を過ぎたものを、ほかのフレームのついでに描く。
std::vector<ScreenWindow*>& AllWindows() {
    static std::vector<ScreenWindow*> all;
    return all;
}
}  // namespace

ScreenWindow::ScreenWindow(App& app) : app_(app) { AllWindows().push_back(this); }

ScreenWindow::~ScreenWindow() {
    Close();
    std::erase(AllWindows(), this);
}

void ScreenWindow::RedrawAfter(double seconds) {
    const double at = platform::NowSeconds() + std::max(seconds, 0.0);
    dueAt_ = dueAt_ > 0 ? std::min(dueAt_, at) : at;
}

void ScreenWindow::RedrawDueOthers() {
    const double now = platform::NowSeconds();
    for (ScreenWindow* w : AllWindows()) {
        if (w == this || w->dueAt_ <= 0 || now < w->dueAt_ || !w->alive_ || !w->Hwnd()) continue;
        w->dueAt_ = 0;
        w->Invalidate();
    }
}

void ScreenWindow::Close() {
    alive_ = false;
    if (caretTimer_ && Hwnd()) KillTimer(Hwnd(), kCaretTimer);
    caretTimer_ = false;
    if (tickTimer_ && Hwnd()) KillTimer(Hwnd(), kTickTimer);
    tickTimer_ = false;
    target_.Reset();
    window_.Destroy();
}

bool ScreenWindow::CreateScreenWindow(const platform::WindowDesc& descIn, int showCmd) {
    platform::WindowDesc desc = descIn;
    desc.captionRgb = theme::CaptionRgb;  // タイトルバーは、使っているテーマの色にする
    desc.darkCaption = !theme::IsLight;
    if (!window_.Create(desc, this)) return false;
    if (!target_.Create(app_.Gfx(), window_.Handle(), window_.Dpi())) return false;
    painter_.Init(app_.Gfx().DWrite());
    ctx_.getClipboardText = [this] { return platform::GetClipboardText(Hwnd()); };
    ctx_.setClipboardText = [this](const std::wstring& s) { platform::SetClipboardText(Hwnd(), s); };
    // テキスト欄がフォーカスを取るまで、IME は切っておく。
    ImmAssociateContextEx(Hwnd(), nullptr, 0);
    imeOn_ = false;
    alive_ = true;
    OnCreated();
    if (HiddenForBench()) showCmd = SW_HIDE;
    ShowWindow(Hwnd(), showCmd);
    if (showCmd != SW_SHOWNOACTIVATE && showCmd != SW_HIDE) SetForegroundWindow(Hwnd());
    Invalidate();
    return true;
}

void ScreenWindow::OnLookChanged() {
    window_.SetCaption(!theme::IsLight, theme::CaptionRgb);
    Invalidate();
}

void ScreenWindow::Invalidate() {
    if (Hwnd() && HiddenForBench()) {
        if (!hiddenFramePosted_) hiddenFramePosted_ = PostMessageW(Hwnd(), kWmHiddenFrame, 0, 0) != FALSE;
        return;
    }
    if (Hwnd()) InvalidateRect(Hwnd(), nullptr, FALSE);
}

void ScreenWindow::Defer(std::function<void()> fn) {
    deferred_.push_back(std::move(fn));
    if (Hwnd()) PostMessageW(Hwnd(), kWmDeferred, 0, 0);
}

void ScreenWindow::RunDeferred() {
    auto list = std::move(deferred_);
    deferred_.clear();
    for (auto& fn : list) {
        if (!alive_) break;
        fn();
    }
    Invalidate();
}

void ScreenWindow::OnInput() {
    chainedFrames_ = 0;
    Invalidate();
}

void ScreenWindow::UpdateModifiers() {
    input_.ctrl = GetKeyState(VK_CONTROL) < 0;
    input_.shift = GetKeyState(VK_SHIFT) < 0;
    input_.alt = GetKeyState(VK_MENU) < 0;
}

void ScreenWindow::UpdateMouse(LPARAM lp) {
    const float s = window_.Scale();
    input_.mouseX = GET_X_LPARAM(lp) / s;
    input_.mouseY = GET_Y_LPARAM(lp) / s;
    input_.mouseInside = true;
}

void ScreenWindow::MouseMoved(LPARAM lp) {
    const float s = window_.Scale();
    const float x = GET_X_LPARAM(lp) / s, y = GET_Y_LPARAM(lp) / s;
    if (mouseLocked_) {
        // 動きを数えてから、カーソルをドラッグを始めた所へ戻す。こうすれば画面の端に届かない。
        input_.mouseDX += x - anchorX_;
        input_.mouseDY += y - anchorY_;
        if (x != anchorX_ || y != anchorY_) {
            POINT p{static_cast<LONG>(std::lround(anchorX_ * s)), static_cast<LONG>(std::lround(anchorY_ * s))};
            ClientToScreen(Hwnd(), &p);
            SetCursorPos(p.x, p.y);  // その自身の WM_MOUSEMOVE が固定位置で来る: 動きは 0
        }
        input_.mouseX = anchorX_;
        input_.mouseY = anchorY_;
        input_.mouseInside = true;
        return;
    }
    if (input_.mouseInside) {
        input_.mouseDX += x - input_.mouseX;
        input_.mouseDY += y - input_.mouseY;
    }
    UpdateMouse(lp);
}

namespace {
ui::PenApiChoice PenChoice() {
    switch (platform::GetPenApi()) {
        case platform::PenApi::WindowsInk: return ui::PenApiChoice::WindowsInk;
        case platform::PenApi::WinTab: return ui::PenApiChoice::WinTab;
        case platform::PenApi::Auto: break;
    }
    return ui::PenApiChoice::Auto;
}
}  // namespace

bool ScreenWindow::PenPointer(UINT msg, WPARAM wp) {
    const UINT32 id = GET_POINTERID_WPARAM(wp);
    POINTER_INPUT_TYPE type{};
    if (!GetPointerType(id, &type) || type != PT_PEN) return false;
    pen_.SetApi(PenChoice());
    if (pen_.Api() != ui::PenApiChoice::WindowsInk) wintab_.Open(Hwnd());
    const uint64_t now = GetTickCount64();
    if (msg == WM_POINTERLEAVE) {
        PenButton(pen_.PenGone(input_, now));
        input_.mouseInside = false;  // (窓の外か、ペンを遠ざけた: 筆の輪を消す)
        OnInput();
        return true;
    }
    if (!penFeedbackOff_) {
        // 描いている間に Windows が「長押し = 右クリック」の輪やタップの波紋を出さないように。
        penFeedbackOff_ = true;
        BOOL off = FALSE;
        for (FEEDBACK_TYPE f : {FEEDBACK_PEN_PRESSANDHOLD, FEEDBACK_PEN_TAP, FEEDBACK_PEN_DOUBLETAP, FEEDBACK_PEN_BARRELVISUALIZATION}) {
            SetWindowFeedbackSetting(Hwnd(), f, 0, sizeof(off), &off);
        }
    }
    // 前のメッセージから後の点を全部 (Windows がまとめた分も)。履歴は新しい順。
    POINTER_PEN_INFO history[64];
    UINT32 count = static_cast<UINT32>(std::size(history));
    if (!GetPointerPenInfoHistory(id, &count, history) || count == 0) {
        count = 1;
        if (!GetPointerPenInfo(id, &history[0])) return true;
    }
    count = std::min(count, static_cast<UINT32>(std::size(history)));
    const float s = window_.Scale();
    for (UINT32 i = count; i-- > 0;) {
        const POINTER_PEN_INFO& pi = history[i];
        POINT p = pi.pointerInfo.ptPixelLocation;
        ScreenToClient(Hwnd(), &p);
        ui::PenPoint pt;
        pt.x = p.x / s;
        pt.y = p.y / s;
        // 離したメッセージ (WM_POINTERUP) の点は、もう触れていない
        pt.contact = (pi.pointerInfo.pointerFlags & POINTER_FLAG_INCONTACT) != 0 && !(msg == WM_POINTERUP && i == 0);
        if (pi.penMask & PEN_MASK_PRESSURE) pt.inkPressure = std::clamp(pi.pressure / 1024.f, 0.f, 1.f);
        pt.eraser = (pi.penFlags & (PEN_FLAG_ERASER | PEN_FLAG_INVERTED)) != 0;
        pt.barrel = (pi.penFlags & PEN_FLAG_BARREL) != 0;
        PenButton(pen_.Pen(input_, now, pt, wintab_.RecentPressure()));
    }
    OnInput();
    return true;
}

void ScreenWindow::PenButton(const ui::PenRouter::ButtonChange& change) {
    if (change.button < 0) return;
    UpdateModifiers();
    if (change.down) {
        if (!input_.imeComposition.empty()) {  // (マウスと同じ: クリックの前に変換を確定する)
            if (HIMC imc = ImmGetContext(Hwnd())) {
                ImmNotifyIME(imc, NI_COMPOSITIONSTR, CPS_COMPLETE, 0);
                ImmReleaseContext(Hwnd(), imc);
            }
        }
        const uint64_t now = GetTickCount64();
        const float slop = static_cast<float>(GetSystemMetrics(SM_CXDOUBLECLK)) / window_.Scale();
        if (change.button == 0 && now - penDownMs_ <= GetDoubleClickTime() && std::fabs(input_.mouseX - penDownX_) <= slop &&
            std::fabs(input_.mouseY - penDownY_) <= slop) {
            input_.doubleClicked = true;
            penDownMs_ = 0;
        } else if (change.button == 0) {
            penDownMs_ = now;
            penDownX_ = input_.mouseX;
            penDownY_ = input_.mouseY;
        }
        // (キャプチャーは要らない: 触れている間のペンの点は、窓の外でもこの窓に来る)
        // 筆圧の出どころ (変わったときだけ): 効かないとき、どこで止まっているかを見るため
        const ui::PressureFrom from = pen_.LastPressureFrom();
        if (!pressureLogged_ || from != loggedPressure_) {
            pressureLogged_ = true;
            loggedPressure_ = from;
            switch (from) {
                case ui::PressureFrom::WindowsInk: log::Info("ペン: 筆圧を Windows Ink から読んでいます"); break;
                case ui::PressureFrom::WinTab: log::Info("ペン: 筆圧を WinTab から読んでいます"); break;
                case ui::PressureFrom::None: log::Warn("ペン: 筆圧が届いていません (オプションの「ペンの読み方」を変えてみてください)"); break;
            }
        }
    }
}

bool ScreenWindow::MouseFromPen() const {
    // ペンが近い間: 同じ動きがペンの点として来ている (ドライバーが作ったマウスも、Windows が作ったマウスも使わない)
    return pen_.PenNear(GetTickCount64()) || platform::MouseMessageFromPen();
}

void ScreenWindow::AddMouseSample() {
    if (mouseLocked_ || MouseFromPen()) return;
    pen_.SetApi(PenChoice());
    pen_.MouseSample(input_, GetTickCount64(), pen_.Api() != ui::PenApiChoice::WindowsInk ? wintab_.RecentPressure() : std::nullopt);
}

void ScreenWindow::UpdateMouseLock() {
    const bool want = ctx_.MouseLockRequested();
    if (want == mouseLocked_) return;
    mouseLocked_ = want;
    if (want) {
        anchorX_ = input_.mouseX;
        anchorY_ = input_.mouseY;
        SetCursor(nullptr);
    } else {
        SetCursor(CursorHandle(cursor_));
    }
}

void ScreenWindow::MouseButton(int button, LPARAM lp, bool down, bool doubleClick) {
    UpdateMouse(lp);
    UpdateModifiers();
    if (down) {
        // IME が変換中にクリックされたら、まず変換を確定する (どの Windows のテキストボックスも
        // 同じ)。結果は WM_IME_COMPOSITION として同期的に届くので、フォーカスされた欄は、
        // クリックがフォーカスを動かす前の、この同じフレームで受け取る。
        if (!input_.imeComposition.empty()) {
            if (HIMC imc = ImmGetContext(Hwnd())) {
                ImmNotifyIME(imc, NI_COMPOSITIONSTR, CPS_COMPLETE, 0);
                ImmReleaseContext(Hwnd(), imc);
            }
        }
        input_.Press(button);
        if (button == 0) AddMouseSample();  // (動かさずに押して離しても 1 点)
        if (doubleClick && button == 0) input_.doubleClicked = true;
        SetCapture(Hwnd());
    } else {
        input_.Release(button);
        if (!input_.down[0] && !input_.down[1] && !input_.down[2]) ReleaseCapture();
    }
    OnInput();
}

// GPU が失われた (または別のウィンドウがデバイスを作り直した): 描く前に作り直す。スワップ
// チェーンとペインターのブラシはここで、画面自身の物は OnDeviceChanged で、それ以外は
// 持ち主が Gfx::Generation の変化に気づいたときに作り直す。
bool ScreenWindow::EnsureDevice() {
    platform::Gfx& gfx = app_.Gfx();
    if (gfx.Lost() && !app_.RecoverGraphics(*this)) {
        SetTimer(Hwnd(), kDeviceTimer, kDeviceRetryMs, nullptr);
        return false;
    }
    if (target_.Generation() == gfx.Generation()) return true;
    target_.Reset();  // ウィンドウが持つスワップチェーンは同時に 1 つ: 古いほうを先に
    if (!target_.Create(gfx, Hwnd(), window_.Dpi())) {
        SetTimer(Hwnd(), kDeviceTimer, kDeviceRetryMs, nullptr);  // またやってみた (失われたデバイス: そのときは Lost() がそう言う)
        return false;
    }
    painter_.DeviceChanged();
    OnDeviceChanged();
    return true;
}

void ScreenWindow::RunFrame() {
    if (!alive_ || inFrame_ || !EnsureDevice() || !target_.Context()) return;
    inFrame_ = true;
    dueAt_ = 0;  // (今描いている)
    // 続きでないフレーム (タイマー・別の糸からの知らせ・他の窓から) は、続ける回数を数え直す:
    // そうしないと、入力のあとで 4 回使い切ると、次の入力まで RequestRedraw が効かない。
    if (!chainAsked_) chainedFrames_ = 0;
    chainAsked_ = false;
    const ProfileRole role = Profiled();
    std::optional<profile::Suppress> quiet;
    if (role == ProfileRole::Hidden) quiet.emplace();
    if (role == ProfileRole::Main) {
        const uint64_t frame = profile::NewFrame();
        platform::GpuProfiler::Get().BeginFrame(app_.Gfx().D3D(), app_.Gfx().D3DContext(), frame);
    }
    static const uint32_t kMain = profile::Intern("エディター", profile::Category::Editor);
    static const uint32_t kOther = profile::Intern("別のウィンドウ", profile::Category::Editor);
    std::optional<profile::Scope> drawing(std::in_place, role == ProfileRole::Main ? kMain : kOther);
    // (参照を持つ: OnFrame の中で画面が閉じて target_ が空になっても、下の EndDraw まで生きている)
    const Microsoft::WRL::ComPtr<ID2D1DeviceContext> dc = target_.Context();
    const float scale = window_.Scale();
    const float w = target_.Width() / scale;
    const float h = target_.Height() / scale;

    dc->BeginDraw();
    painter_.Begin(dc.Get());
    // このフレームの入力はここで取り、1 フレームだけ生きる物 (押した、ホイール、打ったキー) は
    // ウィンドウ自身の記録からすぐ消す。フレームを描いている間に届いたメッセージ (その中の呼び出しが
    // メッセージキューを回すことがある) は次のフレームで数える。見られないまま、このフレームと
    // 一緒に消されることはない。
    frameInput_ = input_;
    input_.EndFrame();
    ctx_.BeginFrame(&painter_, &frameInput_, {0, 0, w, h}, platform::NowSeconds());
    // このウィンドウがある画面 (モニターの作業領域) を、このウィンドウの DIP で (季節の絵の雪だるま)。
    if (HMONITOR mon = MonitorFromWindow(window_.Handle(), MONITOR_DEFAULTTONEAREST)) {
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        POINT origin{0, 0};
        if (GetMonitorInfoW(mon, &mi) && ClientToScreen(window_.Handle(), &origin)) {
            const RECT& a = mi.rcWork;
            ctx_.SetScreen({static_cast<float>(a.left - origin.x) / scale, static_cast<float>(a.top - origin.y) / scale,
                            static_cast<float>(a.right - a.left) / scale, static_cast<float>(a.bottom - a.top) / scale});
        }
    }
    OnFrame(ctx_, w, h);
    ctx_.RunOverlays();
    // "…" で切れた文字の上にマウスがあれば、全文を札で (ポップアップの中の文字も数えた後。札も重ねて描く)。
    w::CutTextTooltip(ctx_);
    ctx_.RunOverlays();
    ctx_.EndFrame();
    painter_.End();
    HRESULT drawn = S_OK;
    {
        // (Direct2D は描く命令をためておき、ここで GPU に渡す形にする: 文字と図形の CPU の仕事の多くはここ)
        RM_PROFILE("2D の描画を GPU へ送る (EndDraw)", profile::Category::Draw);
        drawn = dc->EndDraw();
    }
    drawing.reset();
    if (role == ProfileRole::Main) platform::GpuProfiler::Get().EndFrame();  // (Direct2D の分も流した後)
    if (!shot_.empty()) {
        platform::Image picture;
        std::string why;
        if (target_.ReadBack(app_.Gfx().D3D(), app_.Gfx().D3DContext(), picture)) {
            for (size_t i = 0; i + 3 < picture.pixels.size(); i += 4) {
                std::swap(picture.pixels[i], picture.pixels[i + 2]);
                picture.pixels[i + 3] = 255;
            }
            const auto png = platform::EncodeRgbaPng(app_.Gfx().Wic(), picture, &why);
            if (png) platform::WriteFileAtomic(shot_, *png, &why);
        }
        if (!why.empty()) log::Error("画面を PNG に残せませんでした: {}", why);
        shot_.clear();
    }
    bool shown = false;
    {
        RM_PROFILE("画面に出す (垂直同期を待つ)", profile::Category::Wait);
        shown = target_.Present();
    }
    // このフレームの間に GPU がなくなった: 次のフレームの前に全部作り直す。
    if (drawn == D2DERR_RECREATE_TARGET || (!shown && app_.Gfx().Lost())) {
        app_.Gfx().MarkLost();
        Invalidate();
    }
    // クリックやキーは、それを見せるウィジェットを描いた後で状態を変えることがある
    // (Esc でダイアログが閉じる、クリックでメニューが開くなど)。そういうフレームの後には、
    // 必ずもう 1 フレーム続ける。
    bool hadInput = !frameInput_.keys.empty() || !frameInput_.chars.empty() || !frameInput_.imeResult.empty() || frameInput_.wheel != 0.f;
    for (int i = 0; i < 3; ++i) hadInput = hadInput || frameInput_.pressed[i] || frameInput_.released[i];
    inFrame_ = false;

    if (!alive_) return;  // OnFrame が画面を閉じたかもしれない
    UpdateIme();
    UpdateMouseLock();
    const ui::Cursor want = ctx_.GetCursor();
    if (want != cursor_) {
        cursor_ = want;
        if (input_.mouseInside && !mouseLocked_) SetCursor(CursorHandle(cursor_));
    }
    // 状態を変えたフレーム (メニューを開いた、ボタンを押したなど) の後にはもう 1 フレーム続け、
    // フレームの前のほうで描いた物も新しい状態を見られるようにする。回数に上限がある。
    if ((ctx_.RedrawRequested() || hadInput) && ++chainedFrames_ < 4) {
        chainAsked_ = true;
        Invalidate();
    }
    // 何かが勝手に動いている (飛んでいるカメラ): フレームを続けて描く。
    if (ctx_.AnimationRequested()) Invalidate();
    ScheduleTick(ctx_.AnimationRequested() ? 0 : ctx_.FrameAfterRequested());
    RedrawDueOthers();
}

namespace {
// 前にいるウィンドウがこのアプリの物 (メインでもパネルのウィンドウでも)。
bool AppInFront() {
    DWORD pid = 0;
    if (HWND f = GetForegroundWindow()) GetWindowThreadProcessId(f, &pid);
    return pid == GetCurrentProcessId();
}
}  // namespace

void ScreenWindow::ScheduleTick(double seconds) {
    HWND h = Hwnd();
    // 見えないとき・ほかのアプリを使っている間は待たない (動く絵は止まる)。戻ってきたら WM_SIZE / WM_PAINT /
    // WM_ACTIVATEAPP がまたフレームを描き、そのフレームがまた求める。
    if (seconds <= 0 || !IsWindowVisible(h) || IsIconic(h) || !AppInFront()) {
        if (tickTimer_) KillTimer(h, kTickTimer);
        tickTimer_ = false;
        return;
    }
    SetTimer(h, kTickTimer, std::max<UINT>(USER_TIMER_MINIMUM, static_cast<UINT>(std::lround(seconds * 1000.0))), nullptr);
    tickTimer_ = true;
    RedrawAfter(seconds);  // (ほかのウィンドウが毎フレーム描いている間は、タイマーが届かない)
}

void ScreenWindow::UpdateIme() {
    HWND h = Hwnd();
    const bool want = ctx_.WantsTextInput();
    if (want != imeOn_) {
        if (!want) {
            if (HIMC imc = ImmGetContext(h)) {
                ImmNotifyIME(imc, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
                ImmReleaseContext(h, imc);
            }
            input_.imeComposition.clear();
        }
        ImmAssociateContextEx(h, nullptr, want ? IACE_DEFAULT : 0);
        imeOn_ = want;
    }
    if (want != caretTimer_) {
        if (want) {
            SetTimer(h, kCaretTimer, 500, nullptr);
        } else {
            KillTimer(h, kCaretTimer);
        }
        caretTimer_ = want;
    }
    if (!want) return;
    if (HIMC imc = ImmGetContext(h)) {
        const ui::Rect cr = ctx_.CaretRect();
        const float s = window_.Scale();
        COMPOSITIONFORM cf{};
        cf.dwStyle = CFS_POINT;
        cf.ptCurrentPos = {static_cast<LONG>(cr.x * s), static_cast<LONG>(cr.y * s)};
        ImmSetCompositionWindow(imc, &cf);
        CANDIDATEFORM cand{};
        cand.dwIndex = 0;
        cand.dwStyle = CFS_EXCLUDE;
        cand.ptCurrentPos = {static_cast<LONG>(cr.x * s), static_cast<LONG>(cr.Bottom() * s)};
        cand.rcArea = {static_cast<LONG>(cr.x * s), static_cast<LONG>(cr.y * s), static_cast<LONG>(cr.Right() * s),
                       static_cast<LONG>(cr.Bottom() * s)};
        ImmSetCandidateWindow(imc, &cand);
        ImmReleaseContext(h, imc);
    }
}

LRESULT ScreenWindow::OnMessage(HWND h, UINT m, WPARAM wp, LPARAM lp, bool& handled) {
    if (!alive_) return 0;  // 扱わなかった -> DefWindowProc
    {
        LRESULT result = 0;
        if (OnWindowMessage(m, wp, lp, result)) {
            handled = true;
            return result;
        }
    }
    handled = true;
    if (wintab_.OnMessage(m, wp, lp)) return 0;  // WinTab の筆圧 (WT_PACKET)
    switch (m) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(h, &ps);
            EndPaint(h, &ps);
            RunFrame();
            return 0;
        }
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) {
                target_.Resize(LOWORD(lp), HIWORD(lp));
                RunFrame();
            }
            return 0;
        case WM_DPICHANGED:
            target_.SetDpi(static_cast<float>(HIWORD(wp)));
            Invalidate();
            return 0;
        case WM_MOVE:
            // 画面の上の位置はフレームごとに窓の位置から求める (季節の飾りなど): 動かしたら描き直す。
            Invalidate();
            return 0;
        case WM_MOUSEMOVE:
            if (platform::GetPenApi() != platform::PenApi::WindowsInk) wintab_.Open(h);
            if (MouseFromPen()) return 0;  // (位置はペンの点から)
            MouseMoved(lp);
            UpdateModifiers();
            AddMouseSample();
            if (!trackingMouse_ && !HiddenForBench()) {  // (見えない窓では「出ていった」がすぐ届いてしまう)
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, h, 0};
                TrackMouseEvent(&tme);
                trackingMouse_ = true;
            }
            OnInput();
            return 0;
        case WM_POINTERDOWN:
        case WM_POINTERUPDATE:
        case WM_POINTERUP:
        case WM_POINTERLEAVE:
            // ペン: ここで全部読む (DefWindowProc に渡さない: 渡すと Windows が同じ動きをマウスのメッセージにもして、
            // 線が 2 重になる・長押しで右クリックになる・押したことが遅れて届く)。タッチは Windows に任せる。
            handled = PenPointer(m, wp);
            return 0;
        case WM_MOUSELEAVE:
            trackingMouse_ = false;
            input_.mouseInside = false;
            OnInput();
            return 0;
        // (ペンが近い間の左ボタンはペンが作る。前からマウスで押していたものを離すのは通す)
        case WM_LBUTTONDOWN:
            if (!MouseFromPen()) MouseButton(0, lp, true, false);
            return 0;
        case WM_LBUTTONDBLCLK:
            if (!MouseFromPen()) MouseButton(0, lp, true, true);
            return 0;
        case WM_LBUTTONUP:
            if (!MouseFromPen() || (input_.down[0] && !pen_.PenDown())) MouseButton(0, lp, false, false);
            return 0;
        case WM_RBUTTONDOWN:
        case WM_RBUTTONDBLCLK: MouseButton(1, lp, true, false); return 0;
        case WM_RBUTTONUP: MouseButton(1, lp, false, false); return 0;
        case WM_MBUTTONDOWN:
        case WM_MBUTTONDBLCLK: MouseButton(2, lp, true, false); return 0;
        case WM_MBUTTONUP: MouseButton(2, lp, false, false); return 0;
        case WM_MOUSEWHEEL:
            input_.wheel += static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA;
            OnInput();
            return 0;
        case WM_CAPTURECHANGED:
        case WM_KILLFOCUS:
            if (m == WM_KILLFOCUS) std::fill(std::begin(input_.keyDown), std::end(input_.keyDown), false);  // キーを離したことは別の所へ行く
            if (pen_.PenDown()) PenButton(pen_.PenGone(input_, GetTickCount64()));
            for (int i = 0; i < 3; ++i) {
                if (input_.down[i]) input_.released[i] = true;
                input_.down[i] = false;
            }
            OnInput();
            handled = false;
            return 0;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            UpdateModifiers();
            // 離したことが届かなかった右・中ボタン (押している間はショートカットが止まる): 本当の状態に直す
            if (!GetSystemMetrics(SM_SWAPBUTTON)) {
                if (input_.down[1] && GetKeyState(VK_RBUTTON) >= 0) input_.Release(1);
                if (input_.down[2] && GetKeyState(VK_MBUTTON) >= 0) input_.Release(2);
            }
            // Ctrl+Alt+Shift+F12: GPU が失われたことにする (本当にリセットせずに、戻る道を試すため)。
            if (wp == VK_F12 && input_.ctrl && input_.alt && input_.shift) {
                log::Warn("GPU のデバイスが失われたことにします (Ctrl+Alt+Shift+F12: 作り直しの試し)");
                app_.Gfx().MarkLost();
                Invalidate();
                return 0;
            }
            const ui::Key k = MapKey(wp);
            if (k != ui::Key::None) {
                input_.keys.push_back({k, input_.ctrl, input_.shift, input_.alt});
                input_.keyDown[static_cast<int>(k)] = true;
                OnInput();
            }
            handled = m == WM_KEYDOWN;  // Alt+F4 / Alt+Space が働くようにしておく
            return 0;
        }
        case WM_KEYUP: {
            UpdateModifiers();
            const ui::Key k = MapKey(wp);
            if (k != ui::Key::None) {
                input_.keyDown[static_cast<int>(k)] = false;
                OnInput();
            }
            return 0;
        }
        case WM_SYSKEYUP: {
            // Alt を押している間に離したキー (Alt+Space、Alt+W など) は WM_KEYUP ではなくここに来る。
            // それも離れたことにする (2026-11-19: 前は押されたままになり、3D のシーンビューが勝手に飛び続けた)。
            UpdateModifiers();
            if (const ui::Key k = MapKey(wp); k != ui::Key::None) {
                input_.keyDown[static_cast<int>(k)] = false;
                OnInput();
            }
            // Alt や F10 だけを押すと (空の) システムメニューのモードに入り、次のキーを飲み込んでしまう。
            if (wp == VK_MENU || wp == VK_F10) return 0;
            handled = false;
            return 0;
        }
        case WM_CHAR: {
            const wchar_t ch = static_cast<wchar_t>(wp);
            if (ch >= 0x20 && ch != 0x7F) {
                input_.chars.push_back(ch);
                OnInput();
            }
            return 0;
        }
        case WM_IME_SETCONTEXT:
            // 変換中の文字列は自分で描く (欄の中にそのまま)。
            return DefWindowProcW(h, m, wp, lp & ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW));
        case WM_IME_STARTCOMPOSITION:
            UpdateIme();
            return 0;
        case WM_IME_COMPOSITION: {
            if (HIMC imc = ImmGetContext(h)) {
                if (lp & GCS_RESULTSTR) input_.imeResult += ReadImeString(imc, GCS_RESULTSTR);
                if (lp & GCS_COMPSTR) {
                    input_.imeComposition = ReadImeString(imc, GCS_COMPSTR);
                    input_.imeCursor = (lp & GCS_CURSORPOS) ? LOWORD(ImmGetCompositionStringW(imc, GCS_CURSORPOS, nullptr, 0))
                                                            : static_cast<int>(input_.imeComposition.size());
                } else if (lp & GCS_RESULTSTR) {
                    input_.imeComposition.clear();
                }
                ImmReleaseContext(h, imc);
            }
            OnInput();
            return 0;  // 先へ渡さない。WM_IME_CHAR / WM_CHAR が重ならないように
        }
        case WM_IME_ENDCOMPOSITION:
            input_.imeComposition.clear();
            OnInput();
            return 0;
        case WM_IME_CHAR:
            return 0;
        case WM_SETCURSOR:
            if (mouseLocked_) {
                SetCursor(nullptr);  // ドラッグでカメラを回している間は隠す
                return TRUE;
            }
            if (LOWORD(lp) == HTCLIENT) {
                SetCursor(CursorHandle(cursor_));
                return TRUE;
            }
            handled = false;
            return 0;
        case WM_TIMER:
            if (wp == kCaretTimer) {
                Invalidate();
            } else if (wp == kTickTimer) {
                KillTimer(h, kTickTimer);
                tickTimer_ = false;
                Invalidate();
            } else if (wp == kDeviceTimer) {
                KillTimer(h, kDeviceTimer);
                Invalidate();  // 次のフレームでもう一度 GPU を試す
            } else {
                OnTimer(wp);
            }
            return 0;
        case WM_CLOSE:
            OnCloseRequested();
            return 0;
        case WM_QUERYENDSESSION:
            return OnQueryEndSession() ? TRUE : FALSE;
        case WM_ENDSESSION:
            if (wp) OnEndSession();
            return 0;
        case WM_ACTIVATEAPP:
            if (wp) Invalidate();  // このアプリに戻ってきた: 止めていた動く絵をまた動かす
            if (wp) wintab_.BringToFront();  // (WinTab の点がほかのアプリでなくこちらに来るように)
            OnOtherMessage(m, wp, lp);
            handled = false;
            return 0;
        case kWmDeferred:
            RunDeferred();
            return 0;
        case kWmHiddenFrame:
            hiddenFramePosted_ = false;
            RunFrame();
            return 0;
        case WM_SETTINGCHANGE:
            // Windows の明るい / 暗いの設定が変わった ("PC の設定に合わせる" のため)。
            if (lp && std::wstring_view(reinterpret_cast<const wchar_t*>(lp)) == L"ImmersiveColorSet") app_.SystemThemeChanged();
            handled = false;
            return 0;
        default:
            OnOtherMessage(m, wp, lp);
            handled = false;
            return 0;
    }
}

}  // namespace rm::editor
