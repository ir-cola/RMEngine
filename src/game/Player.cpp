#include "game/Player.h"

#include "base/Json.h"
#include "base/Log.h"
#include "base/Profiler.h"
#include "base/Utf.h"
#include "core/FrameStep.h"
#include "core/pak/Pak.h"
#include "core/reflect/Data.h"
#include "game/Splash.h"
#include "platform/Crypto.h"
#include "platform/GpuProfiler.h"
#include "platform/Shell.h"
#include "platform/Window.h"

#include <chrono>
#include <cstdio>
#include <format>
#include <fstream>
#include <mutex>
#include <thread>
#include <utility>
#include <algorithm>

#include <imm.h>
#include <Xinput.h>
#pragma comment(lib, "imm32.lib")   // (ゲームの入力欄の IME)
#pragma comment(lib, "xinput.lib")  // (起動のロゴをパッドで飛ばす)

namespace rm::game {

namespace {

// ゲームの入力欄が使うキー (ほかのキーは集めない: ゲームはキーを GetAsyncKeyState で読む)。↑ ↓ Tab PageUp PageDown は
// デバッグコンソール (履歴・名前の補完・ログを流す) が使う (2026-12-10。ゲーム UI の入力欄は使わない)。
ui::Key EditKey(WPARAM vk) {
    switch (vk) {
        case VK_LEFT: return ui::Key::Left;
        case VK_RIGHT: return ui::Key::Right;
        case VK_UP: return ui::Key::Up;
        case VK_DOWN: return ui::Key::Down;
        case VK_TAB: return ui::Key::Tab;
        case VK_PRIOR: return ui::Key::PageUp;
        case VK_NEXT: return ui::Key::PageDown;
        case VK_HOME: return ui::Key::Home;
        case VK_END: return ui::Key::End;
        case VK_BACK: return ui::Key::Backspace;
        case VK_DELETE: return ui::Key::Delete;
        case VK_RETURN: return ui::Key::Enter;
        case VK_ESCAPE: return ui::Key::Escape;
        case 'A': return ui::Key::A;
        case 'C': return ui::Key::C;
        case 'V': return ui::Key::V;
        case 'X': return ui::Key::X;
        default: return ui::Key::None;  // VK_PROCESSKEY (IME が食べたキー) も
    }
}

std::wstring ReadIme(HIMC imc, DWORD type) {
    const LONG bytes = ImmGetCompositionStringW(imc, type, nullptr, 0);
    if (bytes <= 0) return {};
    std::wstring s(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
    ImmGetCompositionStringW(imc, type, s.data(), static_cast<DWORD>(bytes));
    return s;
}

// vsync なしのフレームの待ち: 高精度の待ちタイマー (Windows 10 1803 以降) で `until` まで待つ。無ければ sleep_until
// (こちらは OS の刻み (約 15.6 ms) に丸められ、目標 144 fps が 64 fps になったりした - 2026-12-04)。
void WaitUntil(std::chrono::steady_clock::time_point until) {
    static const HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    const auto left = std::chrono::duration_cast<std::chrono::nanoseconds>(until - std::chrono::steady_clock::now()).count();
    if (left <= 0) return;
    LARGE_INTEGER due;
    due.QuadPart = -(left / 100);  // (負: 今からの長さ。100 ns 単位)
    if (timer && due.QuadPart < 0 && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
        WaitForSingleObject(timer, INFINITE);
        return;
    }
    std::this_thread::sleep_until(until);
}

// exe の隣の game.log (そのフォルダに書けるとき。Program Files の下では書けない)。
void InstallLog(const std::filesystem::path& folder) {
    static std::ofstream file;
    static std::mutex mtx;
    file.open(folder / kLogName, std::ios::binary | std::ios::trunc);
    if (!file) return;
    log::AddSink([](const log::Entry& e) {
        std::lock_guard lock(mtx);
        const char* tag = e.level == log::Level::Error ? "ERROR" : e.level == log::Level::Warn ? "WARN " : "INFO ";
        file << std::format("{:9.3f} {} {}\n", e.time, tag, e.text);
        file.flush();
    });
}

class Frame final : public Host, public platform::WindowListener {
public:
    Frame(const RmGameImage& image, bool smoke, int benchFrames)
        : image_(image), smoke_(smoke || benchFrames > 0), bench_(std::clamp(benchFrames, 0, static_cast<int>(profile::kHistory) - 10)), folder_(platform::ExeDirectory()) {}

    int Run() {
        InstallLog(folder_);
        log::Info("ゲームを始めます: {} (書き出しの番号 {})", image_.title ? image_.title : "", image_.build);
        if (!OpenPak()) return Fail(error_);
        for (unsigned long long i = 0; i < image_.count; ++i) {
            const RmLinkedPlugin& p = image_.plugins[i];
            if (!p.author || !p.name) continue;
            log::Info("プラグイン: {} / {}", p.author, p.name);
            if (!p.registerRuntime) continue;
            registry_.BeginPlugin({p.author, p.name});
            p.registerRuntime(registry_);
            registry_.EndPlugin();
        }
        const auto makers = registry_.Contributions<GameInfo>(kGamePoint);
        if (makers.empty()) return Fail("このゲームにはゲームを作るプラグイン (ゲーム制作) が入っていません");
        if (!gfx_.Init()) return Fail("GPU (Direct3D 11) を使えません");
        game_ = makers.front().item->create(*this);
        std::string err;
        if (!game_ || !game_->Open(&err)) return Fail(err.empty() ? std::string("ゲームを読めませんでした") : err);

        // 窓を先に出し、起動のロゴを見せている間に読む (設計 NEXT_DESIGN 16 章)。読み込みが長くても窓はすぐ出る。
        display_ = InRange(game_->GetDisplay());
        platform::WindowDesc d;
        d.title = Utf8ToWide(title_.empty() ? std::string(image_.title ? image_.title : "Game") : title_);
        d.widthDip = display_.width;
        d.heightDip = display_.height;
        d.minWidthDip = kMinWidth;
        d.minHeightDip = kMinHeight;
        d.captionRgb = 0x000000;
        if (!window_.Create(d, this)) return Fail("ウィンドウを作れませんでした");
        ImmAssociateContextEx(window_.Handle(), nullptr, 0);  // IME は入力欄に打つ間だけ (SetTextInput)
        if (Covers(display_)) window_.SetPlace(true, 0, 0);
        if (!target_.Create(gfx_, window_.Handle(), window_.Dpi())) return Fail("描く場所 (スワップチェーン) を作れませんでした");
        TellDisplay();
        // --smoke (書き出しの確認) は窓を見せない: 見えない窓のまま同じように描く (Present は隠れていても成功する)。
        // 確認の間に画面に窓が出て、使う人の操作のじゃまにならないように。起動のロゴも出さない。
        if (!smoke_) ShowWindow(window_.Handle(), SW_SHOWNORMAL);
        ReadSplash();
        painter_.Init(gfx_.DWrite());
        bool loaded = false;
        if (!splash_.cards.empty() && !smoke_) {
            if (!RunSplash(loaded, err)) return Fail(err);
            if (quit_) {  // (ロゴの間に窓を閉じた)
                if (loaded) game_->Stop();
                window_.Destroy();
                return 0;
            }
        }
        if (!loaded) {
            DrawBlank();  // (読み込みと最初のフレームは重いことがある: その間、白い窓のままにしない)
            if (!game_->Load(&err)) return Fail(err.empty() ? std::string("ゲームを読めませんでした") : err);
        }
        presses_ = {};  // (ロゴを飛ばしたクリックをゲームに渡さない)
        started_ = true;

        auto last = std::chrono::steady_clock::now();
        const auto begun = last;
        double due = 0;  // 次のフレームを始める時刻 (begun からの秒。vsync なしのとき)
        int frames = 0;
        double smokeTime = 0;  // --smoke: 進めたゲームの時間 (秒)
        constexpr double kSmokeSeconds = 0.1;
        int benchSeen = 0;      // --bench: 描いたコマ
        double benchStart = 0;  // --bench: 計り始めた時刻 (begun からの秒)
        while (!quit_) {
            {
                RM_PROFILE("窓の知らせ", profile::Category::Editor);
                MSG msg;
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    if (msg.message == WM_QUIT) quit_ = true;
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            }
            if (quit_) break;
            // 最小化中: 何も見えないので、描きも鳴らしもしない。メッセージを待つ (ループでコアを
            // 使わない)。離れていた時間は数えない。
            if (IsIconic(window_.Handle()) && !smoke_) {
                WaitMessage();
                last = std::chrono::steady_clock::now();
                continue;
            }
            const auto now = std::chrono::steady_clock::now();
            // 最大でも 4 分の 1 秒まで (エディターの Play と同じ): 長くかかったフレーム (ウィンドウを
            // ドラッグした、PC が忙しい) があっても、ものが飛ばない。ブレークポイントで止まった後は 1 コマ分。
            const double dt = PlayStep(std::chrono::duration<double>(now - last).count(), IsDebuggerPresent() != FALSE, display_.targetFps);
            last = now;
            if (bench_ > 0) {
                // --bench: 始めの kBenchWarm コマ (読み込み・物理の世界を作る) を飛ばしてから、時間の内訳を記録する。
                if (benchSeen == kBenchWarm) {
                    profile::Clear();
                    profile::SetRecording(true);
                    benchStart = std::chrono::duration<double>(now - begun).count();
                }
                platform::GpuProfiler::Get().BeginFrame(gfx_.D3D(), gfx_.D3DContext(), profile::NewFrame());
            }
            {
                RM_PROFILE("ゲームを進める", profile::Category::Systems);
                if (std::exchange(toggleAsked_, false)) game_->ToggleFullscreen();
                game_->Update(dt);
            }
            ApplyDisplay();
            smokeTime += dt;
            if (!DrawFrame()) {
                if (!Recover()) return Fail("描けませんでした (GPU が失われ、作り直せませんでした)");
                continue;
            }
            if (bench_ > 0 && ++benchSeen >= kBenchWarm + bench_) {
                BenchReport(std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count() - benchStart);
                break;
            }
            // vsync なし: 1 秒に目標のフレーム数を超えない (--bench は待たない: 1 コマの重さを計る)。
            if (!display_.vsync && display_.targetFps > 0 && bench_ == 0) {
                using Seconds = std::chrono::duration<double>;
                due = NextFrameDue(due, Seconds(std::chrono::steady_clock::now() - begun).count(), 1.0 / display_.targetFps);
                WaitUntil(begun + std::chrono::duration_cast<std::chrono::steady_clock::duration>(Seconds(due)));
            }
            // --smoke: 5 フレーム描き、ゲームの時間も 0.1 秒は進める (速い PC だと 5 フレームが 20 ms ほどで終わり、
            // 物理の固定の刻みが 1 度も来ないことがあった: 2026-11-28 check_export の game_tilemap)。
            if (smoke_ && bench_ == 0 && ++frames >= 5 && smokeTime >= kSmokeSeconds) break;
        }
        game_->Stop();
        ReleaseCursor();
        if (bench_ > 0) {
            log::Info("ゲームを終わりました (--bench)");
        } else if (smoke_) {
            log::Info("ゲームを終わりました (--smoke: {} フレーム描けました)", frames);
        } else {
            log::Info("ゲームを終わりました");
        }
        window_.Destroy();
        return 0;
    }

    // --- Host -------------------------------------------------------------------------------------
    std::optional<std::string> Read(std::string_view path, std::string* error) const override {
        RM_PROFILE("アセットのファイルを読む", profile::Category::Systems);
        std::optional<std::string> out = pak_.Read(path, error);
        if (profile::Recording()) profile::Note("ファイルを読んだ (KB)", out ? static_cast<float>(out->size()) / 1024.f : 0.f);
        return out;
    }
    const RuntimeRegistry& Registry() const override { return registry_; }
    platform::Gfx& Graphics() override { return gfx_; }
    std::filesystem::path Folder() const override { return folder_; }
    void Log(int level, std::string_view text) override {
        if (level >= 2) {
            log::Error("{}", text);
        } else if (level == 1) {
            log::Warn("{}", text);
        } else {
            log::Info("{}", text);
        }
    }
    void SetTitle(std::string_view title) override {
        title_ = std::string(title);
        if (window_.Handle()) window_.SetTitle(Utf8ToWide(title_));
    }
    PointerPresses TakePointerPresses() override { return std::exchange(presses_, PointerPresses{}); }
    ui::TypedText TakeTyped() override {
        ui::TypedText out = std::exchange(typed_, ui::TypedText{});
        typed_.imeComposition = out.imeComposition;  // (変換中の文字はフレームをまたいで残る)
        typed_.imeCursor = out.imeCursor;
        return out;
    }
    void SetTextInput(bool want, float x, float y, float w, float h) override {
        const HWND hwnd = window_.Handle();
        if (!hwnd) return;
        if (want != textWanted_) {
            textWanted_ = want;
            if (!want) {
                if (HIMC imc = ImmGetContext(hwnd)) {
                    ImmNotifyIME(imc, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
                    ImmReleaseContext(hwnd, imc);
                }
                typed_ = {};
            }
            ImmAssociateContextEx(hwnd, nullptr, want ? IACE_DEFAULT : 0);
        }
        if (!want) return;
        // 候補の窓をその欄の下に (変換中の文字は欄の中にゲームが描く)。
        if (HIMC imc = ImmGetContext(hwnd)) {
            const float s = target_.Dpi() / 96.f;
            COMPOSITIONFORM cf{};
            cf.dwStyle = CFS_POINT;
            cf.ptCurrentPos = {static_cast<LONG>(x * s), static_cast<LONG>(y * s)};
            ImmSetCompositionWindow(imc, &cf);
            CANDIDATEFORM cand{};
            cand.dwIndex = 0;
            cand.dwStyle = CFS_EXCLUDE;
            cand.ptCurrentPos = {static_cast<LONG>(x * s), static_cast<LONG>((y + h) * s)};
            cand.rcArea = {static_cast<LONG>(x * s), static_cast<LONG>(y * s), static_cast<LONG>((x + w) * s), static_cast<LONG>((y + h) * s)};
            ImmSetCandidateWindow(imc, &cand);
            ImmReleaseContext(hwnd, imc);
        }
    }
    void Quit() override { quit_ = true; }
    void SetDisplay(const Display& display) override { wanted_ = InRange(display); }
    Vec2 WindowRoom() const override {
        const SIZE s = platform::LargestWindowClient(window_.Handle());
        return {static_cast<float>(s.cx), static_cast<float>(s.cy)};
    }
    std::optional<Vec2> CursorFrame(bool visible, bool locked) override {
        const HWND hwnd = window_.Handle();
        cursorHidden_ = !visible || locked;
        // --smoke (人がいない) と、ウィンドウが前にないときは閉じ込めない (ほかのアプリのマウスを取らない)。
        const bool want = locked && hwnd && !smoke_ && GetForegroundWindow() == hwnd && !IsIconic(hwnd);
        if (!want) {
            ReleaseCursor();
            return std::nullopt;
        }
        RECT client{};
        GetClientRect(hwnd, &client);
        POINT corner[2] = {{client.left, client.top}, {client.right, client.bottom}};
        MapWindowPoints(hwnd, nullptr, corner, 2);
        const RECT screen{corner[0].x, corner[0].y, corner[1].x, corner[1].y};
        const POINT center{(screen.left + screen.right) / 2, (screen.top + screen.bottom) / 2};
        Vec2 moved{0, 0};
        POINT p{};
        if (cursorLocked_ && GetCursorPos(&p)) {
            const float scale = target_.Dpi() / 96.f;
            moved = {static_cast<float>(p.x - center.x) / scale, static_cast<float>(p.y - center.y) / scale};
        }
        ClipCursor(&screen);  // (窓が動いたかもしれない: 毎フレーム)
        SetCursorPos(center.x, center.y);
        SetCursor(nullptr);
        cursorLocked_ = true;
        return moved;
    }
    // クライアント領域の上のマウス (DIP。Draw に渡される大きさ)。このウィンドウが手前にあるときだけ。
    std::optional<Vec2> Pointer() const override {
        const HWND hwnd = window_.Handle();
        if (!hwnd || GetForegroundWindow() != hwnd) return std::nullopt;
        POINT p{};
        RECT client{};
        if (!GetCursorPos(&p) || !ScreenToClient(hwnd, &p) || !GetClientRect(hwnd, &client)) return std::nullopt;
        if (p.x < client.left || p.y < client.top || p.x >= client.right || p.y >= client.bottom) return std::nullopt;
        const float scale = target_.Dpi() / 96.f;
        return Vec2{static_cast<float>(p.x) / scale, static_cast<float>(p.y) / scale};
    }

    // --- Window -----------------------------------------------------------------------------------
    LRESULT OnMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, bool& handled) override {
        switch (msg) {
            case WM_SIZE:
                if (target_.Context()) {
                    target_.Resize(LOWORD(lp), HIWORD(lp));
                    // すぐに描き直す (枠をドラッグしている間、上のループは回らない)。
                    if (started_ && wp != SIZE_MINIMIZED && !drawing_) DrawFrame();
                    if (splashing_ && wp != SIZE_MINIMIZED && !drawing_) DrawSplashFrame();
                }
                return 0;
            case WM_DPICHANGED:
                // 別の倍率のモニターに移った: そのモニターの DIP で描く (ウィンドウは、Windows の提案どおり、
                // Window から新しい大きさ - WM_SIZE - をもらう)。
                if (target_.Context()) target_.SetDpi(static_cast<float>(HIWORD(wp)));
                return 0;
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
                ++presses_.down;
                skipAsked_ = skipAsked_ || splashing_;
                return 0;
            case WM_RBUTTONDOWN:
            case WM_MBUTTONDOWN:
                skipAsked_ = skipAsked_ || splashing_;
                return 0;
            case WM_LBUTTONUP:
                ++presses_.up;
                return 0;
            // スクリプトが隠したカーソル (rm::Mouse::SetVisible / SetLocked): クライアント領域の上では描かない。
            case WM_SETCURSOR:
                if (cursorHidden_ && LOWORD(lp) == HTCLIENT) {
                    SetCursor(nullptr);
                    handled = true;
                    return TRUE;
                }
                return 0;
            // 前でなくなった: 閉じ込めたカーソルを放す (ゲームは次のフレームで Locked() == false を見る)。
            case WM_ACTIVATE:
                if (LOWORD(wp) == WA_INACTIVE) ReleaseCursor();
                return 0;
            case WM_KILLFOCUS:
                ReleaseCursor();
                return 0;
            // ゲームの入力欄 (打っている間だけ集める。そうでないときは何もしない: Windows のまま)。
            case WM_KEYDOWN:
                if (splashing_ && (lp & (1 << 30)) == 0) skipAsked_ = true;  // (押しっぱなしの繰り返しは数えない)
                if (textWanted_) {
                    if (const ui::Key k = EditKey(wp); k != ui::Key::None) {
                        const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0, shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                        typed_.keys.push_back({k, ctrl, shift, false});
                    }
                }
                return 0;
            // Alt+Enter: 全画面とウィンドウ。読み込みの間に押したら、始まってすぐに。ほかの Alt のキーは Windows のまま (Alt+F4 など)。
            case WM_SYSKEYDOWN:
                if (wp != VK_RETURN) return 0;
                if (platform::IsAltEnter(msg, wp, lp)) toggleAsked_ = !toggleAsked_;
                handled = true;
                return 0;
            case WM_SYSCHAR:
                handled = wp == VK_RETURN;  // (Windows に渡すと警告の音が鳴る)
                return 0;
            case WM_CHAR:
                if (textWanted_) {
                    const wchar_t ch = static_cast<wchar_t>(wp);
                    if (ch >= 0x20 && ch != 0x7F) typed_.chars.push_back(ch);
                    handled = true;  // (Esc などの音を鳴らさない)
                }
                return 0;
            case WM_IME_SETCONTEXT:
                // 変換中の文字はゲームが欄の中に描く (Windows の窓は出さない)。
                handled = true;
                return DefWindowProcW(hwnd, msg, wp, lp & ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW));
            case WM_IME_COMPOSITION:
                if (HIMC imc = ImmGetContext(hwnd)) {
                    if (lp & GCS_RESULTSTR) typed_.imeResult += ReadIme(imc, GCS_RESULTSTR);
                    if (lp & GCS_COMPSTR) {
                        typed_.imeComposition = ReadIme(imc, GCS_COMPSTR);
                        typed_.imeCursor = (lp & GCS_CURSORPOS) ? LOWORD(ImmGetCompositionStringW(imc, GCS_CURSORPOS, nullptr, 0))
                                                                : static_cast<int>(typed_.imeComposition.size());
                    } else if (lp & GCS_RESULTSTR) {
                        typed_.imeComposition.clear();
                    }
                    ImmReleaseContext(hwnd, imc);
                }
                handled = true;  // (WM_IME_CHAR / WM_CHAR と重ならないように先へ渡さない)
                return 0;
            case WM_IME_ENDCOMPOSITION:
                typed_.imeComposition.clear();
                typed_.imeCursor = 0;
                handled = true;
                return 0;
            case WM_IME_CHAR:
                handled = true;
                return 0;
            case WM_CLOSE:
                quit_ = true;
                handled = true;
                return 0;
            case WM_DESTROY:
                quit_ = true;
                return 0;
        }
        return 0;
    }

private:
    bool OpenPak() {
        const std::filesystem::path file = folder_ / kPakName;
        std::error_code ec;
        const uint64_t size = std::filesystem::file_size(file, ec);
        if (ec) {
            error_ = std::format("アセットのファイル ({}) がありません。書き出したフォルダのまま起動してください", WideToUtf8(kPakName));
            return false;
        }
        pakFile_ = std::make_shared<std::ifstream>(file, std::ios::binary);
        if (!*pakFile_) {
            error_ = std::format("アセットのファイル ({}) を開けません", WideToUtf8(kPakName));
            return false;
        }
        auto in = pakFile_;
        auto mtx = std::make_shared<std::mutex>();
        return pak_.Open(
            [in, mtx](uint64_t at, size_t n, char* out) {
                std::lock_guard lock(*mtx);
                in->clear();
                in->seekg(static_cast<std::streamoff>(at));
                in->read(out, static_cast<std::streamsize>(n));
                return static_cast<size_t>(in->gcount()) == n;
            },
            size, image_.build, platform::PakCipher(image_.build), &error_);
    }

    // 閉じ込めたカーソルを放す (ClipCursor はシステム全体のもの: ゲームが終わる / 前でなくなるときに必ず)。
    void ReleaseCursor() {
        if (!cursorLocked_) return;
        cursorLocked_ = false;
        ClipCursor(nullptr);
    }

    // 起動のロゴの並び (.rmpak の rm/splash.json) と、その絵のバイト列。無い・壊れている: ロゴを出さない (ゲームは止めない)。
    // --smoke でも読んで、絵を GPU に上げられるかまで確かめる (書き出しの検査。見せはしない)。
    void ReadSplash() {
        splash_ = {};
        std::string why;
        const auto text = pak_.Read(kSplashPath, &why);
        if (!text) return;  // (ロゴを出さない書き出し)
        const auto doc = json::Parse(*text);
        if (!doc) {
            log::Warn("起動のロゴの設定 ({}) が壊れているので、ロゴを出しません", kSplashPath);
            return;
        }
        reflect::Warnings warnings;
        reflect::Load(splash_, *doc, nullptr, &warnings);
        for (const auto& w : warnings) log::Warn("起動のロゴ: {}", w);
        std::vector<SplashCard> cards;
        for (SplashCard& c : splash_.cards) {
            auto bytes = pak_.Read(c.image, &why);
            if (!bytes) {
                log::Warn("起動のロゴの絵 ({}) がありません: {}", c.image, why);
                continue;
            }
            splashBytes_.push_back(std::move(*bytes));
            cards.push_back(std::move(c));
        }
        splash_.cards = std::move(cards);
        if (!LoadSplashImages()) {
            splash_.cards.clear();
            return;
        }
        log::Info("起動のロゴ: {} 枚{}", splash_.cards.size(), smoke_ ? " (--smoke では出しません)" : "");
    }

    // 絵を今の GPU のデバイスに上げる (始めと、GPU が失われて作り直した後)。1 枚も読めないときは false。
    bool LoadSplashImages() {
        splashImages_.clear();
        bool any = false;
        for (size_t i = 0; i < splash_.cards.size(); ++i) {
            std::string why;
            const auto* data = reinterpret_cast<const uint8_t*>(splashBytes_[i].data());
            splashImages_.push_back(platform::LoadBitmapFromMemory(gfx_, target_.Context(), {data, splashBytes_[i].size()}, 0, &why));
            if (!splashImages_.back()) log::Warn("起動のロゴの絵 ({}) を読めません: {}", splash_.cards[i].image, why);
            any = any || splashImages_.back();
        }
        if (!any) log::Warn("起動のロゴの絵を 1 枚も読めないので、ロゴを出しません");
        return any;
    }

    // 起動のロゴを順に見せ、1 枚目が浮かび上がりきったら (窓を閉じずに) ゲームを読む。読めなかったら false と err。
    // 窓を閉じたら quit_ (そのとき読んだかは loaded)。
    // ★ 段階 1 (設計 16-d): 読む間はロゴが止まった絵のまま (Load はこのスレッドで動く)。作業スレッドで読むのは段階 3。
    bool RunSplash(bool& loaded, std::string& err) {
        std::vector<float> seconds;
        for (const SplashCard& c : splash_.cards) seconds.push_back(c.seconds);
        splashClock_ = SplashClock(std::move(seconds), splash_.fade);
        splashing_ = true;
        skipAsked_ = false;
        WORD pads[XUSER_MAX_COUNT] = {};
        for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
            XINPUT_STATE st{};
            if (XInputGetState(i, &st) == ERROR_SUCCESS) pads[i] = st.Gamepad.wButtons;  // (押したままのボタンは数えない)
        }
        auto last = std::chrono::steady_clock::now();
        while (!splashClock_.Done() && !quit_) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) quit_ = true;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (quit_) break;
            const auto now = std::chrono::steady_clock::now();
            splashClock_.Advance(std::chrono::duration<double>(now - last).count(), loaded);
            last = now;
            // 飛ばす: キー・マウスのボタン・パッドのボタン (新しく押したもの)。
            for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
                XINPUT_STATE st{};
                const WORD b = XInputGetState(i, &st) == ERROR_SUCCESS ? st.Gamepad.wButtons : 0;
                if (b & ~pads[i]) skipAsked_ = true;
                pads[i] = b;
            }
            if (std::exchange(skipAsked_, false) && splash_.skippable) splashClock_.Skip(loaded);
            if (IsIconic(window_.Handle())) {
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 16, QS_ALLINPUT);  // (描かないので vsync で待てない: コアを回し続けない)
            } else if (!DrawSplashFrame()) {
                if (!Recover() || !LoadSplashImages()) {
                    splashing_ = false;
                    err = "描けませんでした (GPU が失われ、作り直せませんでした)";
                    return false;
                }
                continue;
            }
            // 1 枚目が出きった (または最小化された・もう 2 枚目): ここで読む。読む間の時間もロゴを出していた時間に数える
            // (時計は消えるところを飛ばさない)。
            if (!loaded && (splashClock_.FullyShown() || splashClock_.Card() > 0 || IsIconic(window_.Handle()))) {
                loaded = true;
                if (!game_->Load(&err)) {
                    splashing_ = false;
                    if (err.empty()) err = "ゲームを読めませんでした";
                    return false;
                }
            }
        }
        splashing_ = false;
        return true;
    }

    // 起動のロゴの今の 1 コマ (vsync で待つ: ロゴの間はコアを回し続けない)。GPU が失われたときは false。
    bool DrawSplashFrame() {
        ID2D1DeviceContext* dc = target_.Context();
        if (!dc) return true;
        drawing_ = true;
        dc->BeginDraw();
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
        const float scale = target_.Dpi() / 96.f;
        const ui::Rect area{0, 0, static_cast<float>(target_.Width()) / scale, static_cast<float>(target_.Height()) / scale};
        const size_t i = splashClock_.Card();
        const bool any = i < splash_.cards.size() && i < splashImages_.size();
        painter_.Begin(dc);
        DrawSplash(painter_, area, splash_.background, any ? splashImages_[i].Get() : nullptr, any && splash_.cards[i].tint, splashClock_.Alpha());
        painter_.End();
        const HRESULT hr = dc->EndDraw();
        drawing_ = false;
        if (hr == D2DERR_RECREATE_TARGET) return false;
        if (target_.Present(1)) return true;
        return !gfx_.Lost();
    }

    // 黒いだけの 1 枚 (窓を出した直後。失敗しても何もしない: 次の DrawFrame が見る)。
    void DrawBlank() {
        ID2D1DeviceContext* dc = target_.Context();
        if (!dc) return;
        dc->BeginDraw();
        dc->Clear(D2D1::ColorF(0, 0, 0, 1));
        if (SUCCEEDED(dc->EndDraw())) target_.Present(0);
    }

    // GPU が失われたときは false (Recover で作り直す)。
    bool DrawFrame() {
        ID2D1DeviceContext* dc = target_.Context();
        if (!dc) return true;
        drawing_ = true;
        dc->BeginDraw();
        dc->SetTransform(D2D1::Matrix3x2F::Identity());
        dc->Clear(D2D1::ColorF(0, 0, 0, 1));
        const float scale = target_.Dpi() / 96.f;
        HRESULT hr = S_OK;
        {
            RM_PROFILE("ゲームを描く", profile::Category::Draw);
            game_->Draw(dc, static_cast<float>(target_.Width()) / scale, static_cast<float>(target_.Height()) / scale);
            RM_PROFILE("2D の描画を GPU へ送る (EndDraw)", profile::Category::Draw);
            hr = dc->EndDraw();
        }
        if (bench_ > 0) platform::GpuProfiler::Get().EndFrame();  // (Direct2D の分も流した後)
        drawing_ = false;
        if (hr == D2DERR_RECREATE_TARGET) return false;
        if (FAILED(hr) && !toldDraw_) {
            log::Warn("描画が失敗しました (0x{:08X})。この後は書きません", static_cast<uint32_t>(hr));
            toldDraw_ = true;
        }
        bool shown = false;
        {
            RM_PROFILE("画面に出す", profile::Category::Wait);
            shown = target_.Present(display_.vsync && bench_ == 0 ? 1u : 0u);  // (--bench は垂直同期を待たない)
        }
        if (shown) return true;
        return !gfx_.Lost();  // (Present が別の理由で失敗した: 次のフレームでもう一度やる)
    }

    // GPU が失われた (ドライバーの更新、GPU のリセット): デバイスとウィンドウの描画先を作り直す。
    // ゲームの描画側は Gfx::Generation が変わるのを見て、自分の分を作り直す。
    bool Recover() {
        log::Warn("GPU が失われたので作り直します ({:08X})", static_cast<uint32_t>(gfx_.LostReason()));
        target_.Reset();
        if (!gfx_.Recreate()) return false;
        painter_.DeviceChanged();
        return target_.Create(gfx_, window_.Handle(), window_.Dpi());
    }

    static constexpr int kMinWidth = 320, kMinHeight = 240;
    static Display InRange(Display d) {
        d.width = std::clamp(d.width, kMinWidth, 7680);
        d.height = std::clamp(d.height, kMinHeight, 4320);
        return d;
    }
    // フルスクリーン / 枠なし: 今いるモニターの全体を、枠のないウィンドウで覆う。
    static bool Covers(const Display& d) { return d.mode != Display::Mode::Windowed; }

    // SetDisplay で頼まれた形にする。Update の外で (窓の大きさが変わると WM_SIZE がその場で描き直すため)。
    void ApplyDisplay() {
        if (!wanted_) return;
        const Display before = std::exchange(display_, *std::exchange(wanted_, std::nullopt));
        const bool resized = !Covers(display_) && (display_.width != before.width || display_.height != before.height);
        const bool place = Covers(display_) != Covers(before) || resized;
        if (place) window_.SetPlace(Covers(display_), display_.width, display_.height);
        if (place || display_.mode != before.mode || display_.vsync != before.vsync || display_.targetFps != before.targetFps) TellDisplay();
    }
    void TellDisplay() const {
        const char* mode = display_.mode == Display::Mode::Fullscreen ? "フルスクリーン" : Covers(display_) ? "枠なしの全画面" : "ウィンドウ";
        log::Info("画面: {}・{} x {} ピクセル・垂直同期 {}・目標 {} FPS", mode, target_.Width(), target_.Height(), display_.vsync ? "あり" : "なし", display_.targetFps);
    }

    // --bench: 記録を閉じ、GPU の結果 (何コマか遅れて届く) を待ってから、「計測:」の行を game.log に書く
    // (エディターの Play の計測 tools/bench_play.ps1 と同じ形)。seconds: 計ったコマの時間の合計。
    void BenchReport(double seconds) {
        profile::NewFrame();  // (最後のコマを履歴に入れる)
        profile::SetRecording(false);
        for (int i = 0; i < 50; ++i) {
            gfx_.D3DContext()->Flush();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            platform::GpuProfiler::Get().BeginFrame(gfx_.D3D(), gfx_.D3DContext(), 0);  // (届いた結果を読むだけ)
            const auto& h = profile::History();
            if (!h.empty() && h.back().gpuMs >= 0) break;
        }
        std::vector<const profile::Frame*> frames;
        for (const profile::Frame& f : profile::History()) frames.push_back(&f);
        log::Info("計測: 窓の中 {} x {} (ピクセル)", target_.Width(), target_.Height());
        for (const std::string& line : profile::ReportHead(frames, bench_, seconds * 1000.0 / bench_)) log::Info("計測: {}", line);
        for (const std::string& line : profile::ReportBody(frames)) log::Info("計測: {}", line);
        platform::GpuProfiler::Get().Release();
    }

    int Fail(const std::string& why) {
        if (game_ && started_) game_->Stop();  // (スクリプトの EndPlay など)
        started_ = false;
        log::Error("{}", why);
        if (!smoke_) MessageBoxW(window_.Handle(), Utf8ToWide(why).c_str(), Utf8ToWide(image_.title ? image_.title : "Game").c_str(), MB_ICONERROR);
        return 1;
    }

    const RmGameImage& image_;
    bool smoke_ = false;
    int bench_ = 0;  // --bench N: 計るコマの数 (0: 計らない)
    static constexpr int kBenchWarm = 60;
    std::filesystem::path folder_;
    std::string error_, title_;
    RuntimeRegistry registry_;
    std::shared_ptr<std::ifstream> pakFile_;
    pak::Reader pak_;
    platform::Gfx gfx_;
    platform::Window window_;
    platform::SwapTarget target_;
    std::unique_ptr<Game> game_;
    Display display_;                // 今の窓の形
    std::optional<Display> wanted_;  // 頼まれた窓の形 (ApplyDisplay)
    bool toggleAsked_ = false;       // Alt+Enter が押された (次の Update の前に Game::ToggleFullscreen)
    bool quit_ = false;
    PointerPresses presses_;  // 前のフレームから今までの左ボタン (TakePointerPresses)
    ui::TypedText typed_;     // 前のフレームから今までに打たれた文字 (TakeTyped。打っている間だけ)
    bool textWanted_ = false; // ゲームが入力欄に打っている (SetTextInput): IME をつないでいる
    bool cursorHidden_ = false;  // スクリプトがカーソルを隠した (CursorFrame)
    bool cursorLocked_ = false;  // カーソルを窓に閉じ込めている (ClipCursor)
    bool started_ = false;   // ウィンドウがあって、ゲームが動いている
    bool drawing_ = false;   // DrawFrame の中 (その中では WM_SIZE は描き直さない)
    bool toldDraw_ = false;  // EndDraw の失敗を知らせた (1 回だけ)
    // 起動のロゴ (ReadSplash・RunSplash)。
    SplashPlan splash_;
    std::vector<std::string> splashBytes_;  // cards と同じ順の絵のファイル (GPU を作り直したら上げ直す)
    std::vector<Microsoft::WRL::ComPtr<ID2D1Bitmap>> splashImages_;
    SplashClock splashClock_;
    ui::Painter painter_;
    bool splashing_ = false;  // ロゴを見せている (WM_SIZE はロゴを描き直す)
    bool skipAsked_ = false;  // ロゴの間にキー・ボタンが押された
};

}  // namespace

int Run(const RmGameImage& image, bool smoke, int benchFrames) {
    Frame frame(image, smoke, benchFrames);
    return frame.Run();
}

}  // namespace rm::game
