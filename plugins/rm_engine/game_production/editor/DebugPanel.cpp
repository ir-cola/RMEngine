#include "rm_engine/game_production/editor/DebugPanel.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "editor/lang/Lang.h"
#include "editor/plugin/Software.h"
#include "editor/widgets/Theme.h"
#include "editor/widgets/Widgets.h"
#include "platform/Gfx.h"
#include "platform/SystemInfo.h"
#include "platform/Win.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "ui/Context.h"

#include <algorithm>
#include <atomic>
#include <format>
#include <limits>
#include <map>
#include <mutex>
#include <unordered_map>

namespace rm::game_production {

namespace w = editor::w;
namespace theme = editor::theme;
using editor::Tr;
using editor::TrF;
using editor::TrKey;
using editor::TrU8;
using ui::Rect;

// --- パネル ---------------------------------------------------------------------------------------

// PC について 1 秒に 1 回読むもの (ほとんど変わらない)。
struct DebugPanel::System {
    std::vector<platform::MonitorDesc> monitors;
    std::optional<platform::GpuDesc> gpu;
    platform::ProcessMemory memory;
    platform::MemoryStatus pcMemory;
    platform::CpuDesc cpu;
    std::optional<platform::CpuMeter::Usage> usage;  // 直近の 1 秒
};

namespace {

constexpr float kRowH = 20, kHeadH = 26, kLabelW = 170;
constexpr size_t kGraphSamples = 240;

std::wstring Mb(uint64_t bytes) { return std::format(L"{:.0f} MB", static_cast<double>(bytes) / (1024.0 * 1024.0)); }

std::wstring FramesText(const FrameMeter::Summary& s) {
    if (s.frames == 0) return Tr(L"描いていません (変わったときだけ描きます。パネルが閉じていても描きません)");
    return TrF(L"{:.0f} FPS ・ 平均 {:.1f} ms ・ 最長 {:.1f} ms ・ 描く時間 {:.2f} ms", s.fps, s.meanMs, s.worstMs, s.workMs);
}

// パッドのボタン (PadA ..) の、その種類のパッドでの名前: "A" / "×" / "B"、"LB" / "L1" / "L" ...
std::wstring PadControlLabel(size_t i, PadKind kind) {
    return Utf8ToWide(ControlLabel(static_cast<InputControl>(kPadControlBase + static_cast<int>(i)), kind));
}

std::wstring PadKindText(PadKind k) {
    switch (k) {
        case PadKind::Xbox: return L"Xbox";
        case PadKind::PlayStation: return L"PlayStation";
        case PadKind::Switch: return L"Switch";
        default: return Tr(L"ほかのパッド");
    }
}

std::wstring ConfirmText(ConfirmButton c) {
    switch (c) {
        case ConfirmButton::Lower: return Tr(L"いつも下のボタンで決定");
        case ConfirmButton::Right: return Tr(L"いつも右のボタンで決定");
        default: return Tr(L"自動 (Switch のパッドだけ右で決定)");
    }
}

bool KeyHeld(int vk) { return !KeyStateUnreadable(vk) && (GetAsyncKeyState(vk) & 0x8000) != 0; }

}  // namespace

FolderWindowLayout DrawFolderWindow(ui::Context& c, float width, float height, std::span<const std::wstring> titles, int& tab, std::wstring_view status,
                                    const std::function<void()>& close) {
    const FolderWindowLayout l = LayoutFolderWindow(width, height);
    w::DrawBar(c, {0, 0, width, height}, theme::Sidebar);  // (図形の縁の下)
    tab = std::clamp(tab, 0, kFolderTabs - 1);
    auto title = [&](int i) { return i < static_cast<int>(titles.size()) ? titles[static_cast<size_t>(i)] : std::wstring(); };
    // 選ばれていないタブ、シート、その上に選ばれたタブ (つなげる: 間に線を引かない)。
    int chosen = tab;
    for (int i = 0; i < kFolderTabs; ++i) {
        if (i != tab && w::FolderTab(c, std::format("folder.tab{}", i), l.tabs[i], title(i), false, kFolderTabRadius)) chosen = i;
    }
    w::DrawFolderSheet(c, l.body, kFolderBodyRadius, tab == 0);
    w::FolderTab(c, std::format("folder.tab{}", tab), l.tabs[tab], title(tab), true, kFolderTabRadius);
    ui::TextStyle ts;
    ts.size = 12;
    ts.color = theme::TextDim;
    ts.v = ui::VAlign::Center;
    c.P().Text(l.grip.Inset(14, 0, 4, 0), status, ts);
    if (w::IconButton(c, "folder.close", l.close, w::Icon::Close) && close) close();
    tab = chosen;
    return l;
}

void DebugPanel::DrawWindow(ui::Context& c, float width, float height, const DebugView& v, const std::function<void()>& close) {
    static const wchar_t* kTitles[kFolderTabs] = {TrKey(L"基本情報"), TrKey(L"コントローラー"), TrKey(L"PC 情報"), TrKey(L"パフォーマンス"),
                                                 TrKey(L"ゲームの中身")};
    std::vector<std::wstring> titles;
    for (const wchar_t* t : kTitles) titles.push_back(Tr(t));
    const std::wstring state = !v.playing ? Tr(L"止まっています") : v.paused ? Tr(L"一時停止しています") : Tr(L"Play 中");
    const FolderWindowLayout l = DrawFolderWindow(c, width, height, titles, tab_, TrF(L"デバッグ ・ {}", state), close);
    Draw(c, l.content, v);
}

void DebugPanel::Draw(ui::Context& c, const Rect& r, const DebugView& v) {
    const double now = platform::NowSeconds();
    if (tab_ != 3) ProfilerView::StopRecording();  // (計るのはパフォーマンスを見ている間だけ)
    WantViewReports();  // (表示中は、ビューが描いたものを知らせてくる)
    padState_ = pads_.Read();
    // PC の情報は「PC 情報」のタブを見ている間だけ、1 秒ごとに読む (2026-12-03: どのタブでも毎秒読み、
    // モニターの名前 (画面の設定を問い合わせる) とスレッドの一覧で、1 秒に 1 回エディターが約 40 ms 止まっていた)。
    // モニターは 5 秒ごと (つなぎ替えはめったにない)。
    if (tab_ == 2 && (!system_ || now - systemAt_ > 1.0)) {
        auto s = std::make_shared<System>();
        if (!system_ || now - monitorsAt_ > 5.0) {
            s->monitors = platform::Monitors(platform::ThisThreadsWindow());
            monitorsAt_ = now;
        } else {
            s->monitors = system_->monitors;
        }
        if (v.gfx) s->gpu = platform::GpuOf(v.gfx->D3D());
        s->memory = platform::MemoryOfThisProcess();
        s->pcMemory = platform::MemoryOfThePc();
        s->cpu = system_ ? system_->cpu : platform::Cpu();  // (変わらない: 1 回だけ読む)
        s->usage = cpuMeter_.Sample();
        system_ = std::move(s);
        systemAt_ = now;
    }

    const Rect view = r;
    // (各タブは自分でスクロールする)
    float& contentH = c.FloatState(c.MakeId(std::format("debug.contentH{}", tab_)), 600.f);
    const std::string scrollId = std::format("debug.scroll{}", tab_);
    const float off = w::BeginScroll(c, scrollId, view, contentH);
    const float x = view.x + 10, width = view.w - 20;
    float y = view.y + 4 - off;
    const float top = y;
    // 表示中のタブ (`tab`) の節。たたまれているか開いているか (タイトルで覚える)。
    auto header = [&](int tab, std::wstring_view title) {
        if (tab != tab_) return false;
        bool& open = open_.try_emplace(std::wstring(title), true).first->second;
        w::CollapsingHeader(c, "debug.h." + WideToUtf8(title), {x, y, width, kHeadH - 4}, title, open);
        y += kHeadH;
        return open;
    };
    auto row = [&](std::wstring_view label, std::wstring_view value, bool lit = false) {
        w::InfoRow(c, {x + 10, y, width - 10, kRowH}, label, value, kLabelW, lit);
        y += kRowH;
    };
    auto gap = [&] { y += 6; };
    auto dangerRow = [&](std::wstring_view label, std::wstring_view value) {
        w::InfoRowDanger(c, {x + 10, y, width - 10, kRowH}, label, value, kLabelW);
        y += kRowH;
    };

    // --- 描く頻度 --------------------------------------------------------------
    if (header(0, Tr(L"フレームの速さ"))) {
        row(Tr(L"シーンビュー"), FramesText(v.sceneView));
        row(Tr(L"ゲームビュー"), FramesText(v.gameView));
        if (v.playing) {
            const FrameMeter::Summary& u = v.update;
            row(Tr(L"ゲームの更新 (Play)"), u.frames == 0 ? Tr(L"止まっています")
                                                          : TrF(L"{:.0f} 回/秒 ・ 平均 {:.1f} ms ・ 最長 {:.1f} ms ・ 1 回の処理 {:.2f} ms", u.fps, u.meanMs,
                                                                u.worstMs, u.workMs));
        }
        if (v.settings) row(Tr(L"目標 FPS (ゲームの設定)"), std::to_wstring(v.settings->targetFps));
        // 直近のフレームのグラフ: Play のもの (間隔と処理)。なければシーンビューの描画。
        const std::vector<float>& a = v.playing ? v.playGraph.intervals : v.sceneGraph.intervals;
        const std::vector<float>& b = v.playing ? v.playGraph.work : v.sceneGraph.work;
        if (!a.empty()) {
            float graphTop = 34;
            for (const float f : a) graphTop = std::max(graphTop, std::min(f * 1.15f, 250.f));
            const float guides[] = {1000.f / 60.f, 1000.f / 30.f, 100.f};
            w::LineGraph(c, {x + 10, y + 2, width - 10, 90}, a, b, graphTop, guides);
            y += 96;
            row(L"", v.playing ? TrF(L"線: Play のフレームの間隔 (アクセントの色)・1 フレームの処理 (注意の色) ・ 横線: 16.7 ms (60 FPS)・33.3 ms (30 FPS)・100 ms ・ 上端 {:.0f} ms", graphTop)
                               : TrF(L"線: シーンビューを描いた間隔 (アクセントの色)・描く時間 (注意の色) ・ 横線: 16.7 ms・33.3 ms・100 ms ・ 上端 {:.0f} ms", graphTop));
        }
        gap();
    }

    // --- プロファイラ: 1 フレームの時間の行き先 (CPU と GPU) --------------------------------------
    if (header(3, Tr(L"時間の内訳 (プロファイラ)"))) {
        y = profiler_.Draw(c, x + 10, y, width - 10, v.playing);
        gap();
    }

    // --- Play ----------------------------------------------------------------------------------------
    if (header(0, Tr(L"Play"))) {
        row(Tr(L"状態"), !v.playing ? Tr(L"止まっています") : v.paused ? Tr(L"一時停止しています") : Tr(L"動いています"), v.playing && !v.paused);
        if (v.playing && v.world) {
            const ScriptWorld& wd = *v.world;
            row(Tr(L"ゲームの時間"), TrF(L"{:.2f} 秒 ・ {} フレーム", wd.time, wd.frame));
            row(Tr(L"本当の時間"), TrF(L"{:.2f} 秒", wd.unscaledTime));
            row(Tr(L"時間の速さ"), TrF(L"{:.2f} 倍", wd.timeScale), wd.timeScale != 1);
            row(Tr(L"コルーチン"), TrF(L"{} 個", std::count_if(wd.coroutines.begin(), wd.coroutines.end(), [](const CoroutineSlot& s) { return !s.dead; })));
            if (v.runner && v.scene) {
                // (int に入らない id は、切り詰めて別のエンティティに当てない: SceneCamera と同じ確かめ)
                const uint64_t camId = v.runner->Camera();
                const SceneEntity* cam = camId > 0 && camId <= static_cast<uint64_t>(std::numeric_limits<int>::max()) ? v.scene->Find(static_cast<int>(camId)) : nullptr;
                row(Tr(L"ゲームのカメラ"), cam ? Utf8ToWide(cam->data.name) : Tr(L"(なし)"));
            }
        }
        row(Tr(L"スクリプトの種類"), TrF(L"{} 種類 (ビルドした DLL の中)", v.scriptTypes));
        if (v.playing) {
            // 固定ステップを一番多く要したフレームは遅れている (そこでゲームが遅くなる)。
            const bool behind = v.fixedSteps >= SystemRunner::kMaxFixedSteps;
            row(Tr(L"物理の刻み (このフレーム)"),
                behind ? TrF(L"{} 回 (上限: 追いつけていません)", v.fixedSteps)
                       : TrF(L"{} 回 (刻み {:.3f} 秒)", v.fixedSteps, v.settings ? v.settings->fixedTimestep : 0.f),
                behind);
        }
        gap();
    }

    // --- スクリプト: 直近のビルドの結果と、ビルド・読み込みのやり直し -----------------------
    if (header(0, Tr(L"スクリプト"))) {
        using State = ScriptBuildOutcome::State;
        const ScriptBuildOutcome& b = v.scriptBuild;
        const std::wstring ago = b.at > 0 ? TrF(L" ({:.0f} 秒前)", std::max(0.0, now - b.at)) : std::wstring();
        if (v.scriptsBuilding) {
            row(Tr(L"ビルド"), Tr(L"ビルドしています…"), true);
        } else if (b.state == State::Failed) {
            dangerRow(Tr(L"ビルド"), TrF(L"失敗しました (エラー {} 個)。前のスクリプトのまま動きます{}", b.errors.size(), ago));
            constexpr size_t kShown = 6;
            for (size_t i = 0; i < std::min(b.errors.size(), kShown); ++i) dangerRow(L"", Utf8ToWide(b.errors[i]));
            if (b.errors.size() > kShown) row(L"", TrF(L"ほか {} 個 (全部はコンソールに)", b.errors.size() - kShown));
        } else if (b.state == State::Ok) {
            row(Tr(L"ビルド"), Tr(L"できました") + ago);
        } else if (b.state == State::NoVisualStudio) {
            dangerRow(Tr(L"ビルド"), Tr(L"Visual Studio 2022 が見つからないので、ビルドできません"));
        } else if (b.state == State::NothingToBuild) {
            row(Tr(L"ビルド"), Tr(L"スクリプトはありません (Assets/Scripts)"));
        } else {
            row(Tr(L"ビルド"), Tr(L"プロジェクトを開いてからは、まだビルドしていません"));
        }
        // ビルドし直す: オブジェクトをすべて作り直す (直した所に失敗し続けるビルド、エンジンのヘッダーが
        // 変わったとき)。読み込み直す: 一番新しい DLL をもう一度使う (スクリプトの値は名前で引き継ぐ)。
        constexpr float kButtonW = 140, kButtonH = 26;
        const Rect rebuild{x + 10 + kLabelW, y + 3, kButtonW, kButtonH};
        const Rect reload{rebuild.Right() + 8, y + 3, kButtonW, kButtonH};
        if (w::Button(c, "debug.rebuild", rebuild, Tr(L"ビルドし直す"), w::ButtonKind::Secondary, !v.scriptsBuilding && v.rebuildScripts != nullptr)) {
            v.rebuildScripts();
        }
        if (w::Button(c, "debug.reload", reload, Tr(L"読み込み直す"), w::ButtonKind::Secondary, !v.scriptsBuilding && v.reloadScripts != nullptr)) {
            v.reloadScripts();
        }
        y += kButtonH + 8;
        row(L"", v.playing ? Tr(L"Play 中にビルド・読み込みしたスクリプトは、■ で止めたときに入れ替わります") : Tr(L"ビルドし直す: 全部作り直します ・ 読み込み直す: いちばん新しい DLL をもう一度読みます"));
        // Visual Studio のデバッガー (再生ボタンの隣の虫と同じ)。
        row(Tr(L"デバッガー"),
            v.debuggerBusy      ? Tr(L"準備しています…")
            : v.debuggerAttached ? (v.scriptsDebuggable ? Tr(L"つながっています (スクリプトは最適化なし)") : Tr(L"つながっています (スクリプトを作り直しています)"))
                                 : Tr(L"つながっていません"),
            v.debuggerAttached);
        const Rect attach{x + 10 + kLabelW, y + 3, kButtonW, kButtonH};
        if (w::Button(c, "debug.debugger", attach, v.debuggerAttached ? Tr(L"デバッガーを外す") : Tr(L"デバッガーをつなぐ"), w::ButtonKind::Secondary,
                      !v.debuggerBusy && v.toggleDebugger != nullptr)) {
            v.toggleDebugger();
        }
        y += kButtonH + 8;
        gap();
    }

    // --- グローバル変数 ---------------------------------------------------------------------------
    if (header(4, Tr(L"グローバル変数"))) {
        if (!v.playing || !v.world) {
            row(L"", Tr(L"Play 中に、今の値が出ます (ゲームの設定の「グローバル変数」)"));
        } else if (v.world->globals.Size() == 0) {
            row(L"", Tr(L"(ありません)"));
        } else {
            for (const auto& [name, value] : v.world->globals.Values()) row(Utf8ToWide(name), Utf8ToWide(FormatGlobalValue(value)));
        }
        gap();
    }

    // --- マウス (コントローラーのタブ) ---------------------------------------------------------------------------------
    if (header(1, Tr(L"マウス"))) {
        POINT cursor{};
        GetCursorPos(&cursor);
        row(Tr(L"画面 (ピクセル)"), std::format(L"{}, {}", cursor.x, cursor.y));
        // (c.In() はこのデバッグの窓のマウス: エディターの窓のものはエディターから。2026-12-07)
        row(Tr(L"エディターの窓 (DIP)"), v.editorMouse ? std::format(L"{:.0f}, {:.0f}", v.editorMouse->x, v.editorMouse->y) : Tr(L"(外)"), v.editorMouse.has_value());
        row(Tr(L"シーンビューの上"), v.sceneMouse ? std::format(L"{:.0f}, {:.0f}", v.sceneMouse->x, v.sceneMouse->y) : Tr(L"(外)"), v.sceneMouse.has_value());
        const Vec2 screen = v.settings ? Vec2{static_cast<float>(v.settings->display.width), static_cast<float>(v.settings->display.height)} : Vec2{};
        row(Tr(L"ゲームの画面"),
            v.gameMouse ? TrF(L"{:.0f}, {:.0f} (画面 {:.0f} x {:.0f}。スクリプトの rm::Mouse::Position)", v.gameMouse->x, v.gameMouse->y, screen.x, screen.y)
                        : Tr(L"(外)"),
            v.gameMouse.has_value());
        std::wstring held;
        const std::pair<int, const wchar_t*> buttons[] = {{VK_LBUTTON, TrKey(L"左")}, {VK_RBUTTON, TrKey(L"右")}, {VK_MBUTTON, TrKey(L"中")},
                                                           {VK_XBUTTON1, TrKey(L"戻る")}, {VK_XBUTTON2, TrKey(L"進む")}};
        for (const auto& [vk, name] : buttons) {
            if (KeyHeld(vk)) held += (held.empty() ? L"" : L" ・ ") + Tr(name);
        }
        row(Tr(L"押しているボタン"), held.empty() ? Tr(L"(なし)") : held, !held.empty());
        if (v.playing && v.world) row(Tr(L"ホイール (このフレーム)"), std::format(L"{:+.1f}", v.world->inputNow.wheel));
        gap();
    }

    // --- キーボード --------------------------------------------------------------------------------
    if (header(1, Tr(L"キーボード"))) {
        std::wstring held;
        for (int vk = 8; vk < 256; ++vk) {
            if (vk == VK_XBUTTON1 || vk == VK_XBUTTON2 || !KeyHeld(vk)) continue;
            // (Shift, Ctrl, Alt の左と右は、同じキーが 2 つ)
            if ((vk >= VK_LSHIFT && vk <= VK_RMENU)) continue;
            held += (held.empty() ? L"" : L" ・ ") + Utf8ToWide(ControlName(vk));
        }
        row(Tr(L"押しているキー"), held.empty() ? Tr(L"(なし)") : held, !held.empty());
        gap();
    }

    // --- ゲームパッド -------------------------------------------------------------------------------
    if (header(1, Tr(L"コントローラー"))) {
        const PadStyle style = v.settings ? v.settings->padStyle : PadStyle::Auto;
        const ConfirmButton confirm = v.settings ? v.settings->confirmButton : ConfirmButton::Auto;
        for (int p = 0; p < kPlayers; ++p) {
            const PadState& s = padState_[static_cast<size_t>(p)];
            // このパッドを使うプレイヤー (Play 中は、スクリプトの rm::Input::SetPlayerPad のとおり)。
            int player = p;
            if (v.playing && v.world) {
                const auto& pads = v.world->playerPad;
                player = static_cast<int>(std::find(pads.begin(), pads.end(), p) - pads.begin());
            }
            const std::wstring who = TrF(L"パッド {} ({}P)", p + 1, player + 1);
            if (!s.connected) {
                row(who, Tr(L"つながっていません"));
                continue;
            }
            const PadKind shown = ShownKind(style, s.kind);
            std::wstring held;
            for (size_t i = 0; i < kPadButtons; ++i) {
                if (s.values[i] >= 0.5f) held += (held.empty() ? L"" : L" ") + PadControlLabel(i, shown);
            }
            std::wstring state = std::format(L"{} ({})", Utf8ToWide(s.name), PadKindText(s.kind));
            state += held.empty() ? Tr(L" ・ 押していません") : TrF(L" ・ 押している: {}", held);
            if (s.battery >= 0) state += TrF(L" ・ 電池 {}/3", s.battery);
            row(who, state, !held.empty());
            // 決定と戻るのボタン (UI のアクションの既定の割り当て: 下で決定・右で戻る。右で決定するパッドは入れ替え)。
            const bool swapped = SwapsConfirm(confirm, s.kind);
            row(L"", TrF(L"決定 {} ・ 戻る {}", PadControlLabel(swapped ? 1 : 0, shown), PadControlLabel(swapped ? 0 : 1, shown)));
            const auto& vals = s.values;
            row(L"", TrF(L"左スティック ({:+.2f}, {:+.2f}) ・ 右スティック ({:+.2f}, {:+.2f}) ・ LT {:.2f} ・ RT {:.2f}", vals[16], vals[17], vals[18], vals[19],
                         vals[14], vals[15]),
                std::fabs(vals[16]) + std::fabs(vals[17]) + std::fabs(vals[18]) + std::fabs(vals[19]) + vals[14] + vals[15] > 0);
        }
        if (PadWatcher::RawPadsUnavailable()) row(L"", Tr(L"PlayStation・Switch のパッドは読めません (Windows.Gaming.Input が使えません)"));
        if (v.settings) {
            row(Tr(L"キーボードとマウス"), TrF(L"{}P (ゲームの設定)", v.settings->keyboardPlayer));
            row(Tr(L"決定ボタン"), ConfirmText(confirm));
        }
        gap();
    }

    // --- ゲームの入力アクション --------------------------------------------------------------------
    if (header(1, Tr(L"入力のアクション (Play 中)"))) {
        if (!v.playing || !v.world) {
            row(L"", Tr(L"Play 中に、ゲームの設定の「入力」の値が出ます (スクリプトが読む値)"));
        } else {
            for (const InputAction& a : v.world->Actions()) {
                const ActionValue val = EvaluateAction(a, v.world->inputNow);
                row(Utf8ToWide(a.name), val.down ? TrF(L"{:+.2f} ・ 押している", val.axis) : std::format(L"{:+.2f}", val.axis), val.down);
            }
            if (v.world->playerActions) row(L"", Tr(L"(遊ぶ人が変えた割り当てで読んでいます)"));
        }
        gap();
    }

    // --- シーン -----------------------------------------------------------------------------------
    if (header(0, Tr(L"シーン")) && v.scene) {
        const std::vector<TreeEntry> tree = v.scene->TreeOrder();
        size_t active = 0, roots = 0, components = 0, scripts = 0, missing = 0;
        std::map<std::string, size_t> byType;
        std::map<std::string, const reflect::TypeDesc*> types;
        for (const reflect::TypeDesc* t : v.scene->ComponentTypes()) types[t->name] = t;
        for (const TreeEntry& t : tree) {
            if (t.activeInHierarchy) ++active;
            if (t.depth == 0) ++roots;
            for (const Component& comp : t.entity->components) {
                ++components;
                ++byType[comp.type];
                const auto it = types.find(comp.type);
                if (!comp.Known() || it == types.end()) {
                    ++missing;
                } else if (it->second->kind == reflect::TypeKind::Script) {
                    ++scripts;
                }
            }
        }
        row(Tr(L"エンティティ"), TrF(L"{} 個 (有効 {} 個 ・ 一番上 {} 個)", tree.size(), active, roots));
        row(Tr(L"部品"), TrF(L"{} 個 (スクリプト {} 個 ・ プラグインが無い {} 個)", components, scripts, missing), missing > 0);
        std::vector<std::pair<size_t, std::string>> most;
        for (const auto& [type, n] : byType) most.push_back({n, type});
        std::sort(most.begin(), most.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
        for (size_t i = 0; i < most.size() && i < 10; ++i) {
            const auto it = types.find(most[i].second);
            const std::wstring label = it != types.end() ? Utf8ToWide(TrU8(it->second->label)) : Utf8ToWide(most[i].second);
            row(L"  " + label, TrF(L"{} 個", most[i].first));
        }
        gap();
    }

    // --- ビューが描いたもの ---------------------------------------------------------------------------
    if (header(3, Tr(L"描画とカメラ"))) {
        const std::vector<ViewReport> views = RecentViews();
        for (const ViewReport& vr : views) {
            row(vr.title, L"", true);
            for (const DebugInfoLine& l : vr.lines) row(L"    " + l.label, l.value, l.lit);
        }
        if (views.empty()) row(L"", Tr(L"(この 1 秒に描いたビューはありません)"));
        gap();
    }

    // --- プラグインの欄 (パーティクル ...) ---------------------------------------------------
    DebugContext ctx;
    ctx.scene = const_cast<Scene*>(v.scene);
    ctx.playing = v.playing;
    ctx.world = v.world;
    if (v.registry) {
        std::vector<const DebugInfoInfo*> infos;
        for (const auto& d : v.registry->Contributions<DebugInfoInfo>(kDebugInfoPoint)) {
            if (d.item->collect) infos.push_back(d.item);
        }
        std::stable_sort(infos.begin(), infos.end(), [](const DebugInfoInfo* a, const DebugInfoInfo* b) { return a->order < b->order; });
        for (const DebugInfoInfo* info : infos) {
            if (!header(static_cast<int>(info->tab), Tr(info->title))) continue;
            std::vector<DebugInfoLine> lines;
            info->collect(ctx, lines);
            for (const DebugInfoLine& l : lines) row(l.label, l.value, l.lit);
            if (lines.empty()) row(L"", Tr(L"(なし)"));
            gap();
        }
    }

    // --- モニター --------------------------------------------------------------------------------
    if (header(2, Tr(L"モニター"))) {
        for (size_t i = 0; i < system_->monitors.size(); ++i) {
            const platform::MonitorDesc& m = system_->monitors[i];
            row(TrF(L"モニター {}", i + 1), m.name + (m.hasWindow ? Tr(L" ← このエディター") : std::wstring()), m.hasWindow);
            std::wstring facts = m.refreshHz > 0 ? TrF(L"{} x {} ・ {} Hz ・ 拡大 {:.0f} %", m.width, m.height, m.refreshHz, m.scale * 100)
                                                  : TrF(L"{} x {} ・ 拡大 {:.0f} %", m.width, m.height, m.scale * 100);
            if (m.primary) facts += Tr(L" ・ メイン");
            row(m.device, facts);
        }
        gap();
    }

    // --- コンソール ---------------------------------------------------------------------------------------
    if (header(0, Tr(L"コンソール"))) {
        const log::Counts n = log::Counted();
        if (n.error > 0) {
            dangerRow(Tr(L"エラー"), TrF(L"{} 個", n.error));
        } else {
            row(Tr(L"エラー"), TrF(L"{} 個", n.error));
        }
        row(Tr(L"警告"), TrF(L"{} 個", n.warn), n.warn > 0);
        row(Tr(L"お知らせ"), TrF(L"{} 個", n.info));
        row(L"", Tr(L"(エディターを起動してから、または 0 に戻してからの数。コンソールの中身は消えません)"));
        if (w::Button(c, "debug.resetCounts", {x + 10 + kLabelW, y + 3, 140, 26}, Tr(L"数を 0 に戻す"), w::ButtonKind::Secondary, n.error + n.warn + n.info > 0)) {
            log::ResetCounted();
        }
        y += 34;
        gap();
    }

    // --- CPU -------------------------------------------------------------------------------------------
    if (header(2, Tr(L"CPU"))) {
        const platform::CpuDesc& cpu = system_->cpu;
        row(Tr(L"名前"), cpu.name.empty() ? Tr(L"(読めません)") : cpu.name, true);
        std::wstring cores = TrF(L"{} コア ・ {} スレッド", cpu.cores, cpu.threads);
        if (cpu.performanceCores > 0) cores += TrF(L" (P コア {} ・ E コア {})", cpu.performanceCores, cpu.efficiencyCores);
        row(Tr(L"コアとスレッド"), cores);
        if (cpu.mhz > 0) row(Tr(L"基本のクロック"), TrF(L"{:.2f} GHz", cpu.mhz / 1000.0));
        if (const auto& u = system_->usage) {
            auto usageBar = [&](double percent) {
                w::ProgressBar(c, {x + 10 + kLabelW, y + 3, std::min(240.f, width - 20 - kLabelW), 8}, static_cast<float>(percent / 100.0));
                y += 14;
            };
            row(Tr(L"使用率 (PC 全体)"), std::format(L"{:.0f} %", u->pc));
            usageBar(u->pc);
            row(Tr(L"使用率 (このソフト)"), TrF(L"{:.1f} % (全部のスレッドで 100 %)", u->thisProcess));
            usageBar(u->thisProcess);
        } else {
            row(Tr(L"使用率"), Tr(L"(はかっています…)"));
        }
        row(Tr(L"このソフトのスレッド"), TrF(L"{} 個 ・ ハンドル {} 個", system_->memory.threads, system_->memory.handles));
        gap();
    }

    // --- メモリ ---------------------------------------------------------------------------------------
    if (header(2, Tr(L"メモリ"))) {
        const platform::MemoryStatus& pc = system_->pcMemory;
        if (pc.total > 0) {
            row(Tr(L"PC のメモリ"), TrF(L"{} 使用中 / 全部 {} ({} %)", Mb(pc.total - pc.available), Mb(pc.total), pc.load), pc.load >= 90);
            w::ProgressBar(c, {x + 10 + kLabelW, y + 3, std::min(240.f, width - 20 - kLabelW), 8}, static_cast<float>(pc.load) / 100.f);
            y += 14;
            row(Tr(L"空いているメモリ"), Mb(pc.available));
            row(Tr(L"確保できる量 (ページファイル込み)"), TrF(L"{} 空き / {}", Mb(pc.commitAvailable), Mb(pc.commitLimit)));
        }
        row(Tr(L"このソフトのメモリ"), TrF(L"{} (いちばん多かったとき {})", Mb(system_->memory.workingSet), Mb(system_->memory.peakWorkingSet)));
        row(Tr(L"このソフトが確保した量"), Mb(system_->memory.committed));
        gap();
    }

    // --- GPU ------------------------------------------------------------------------------------------
    if (header(2, Tr(L"GPU"))) {
        if (const auto& g = system_->gpu) {
            row(Tr(L"GPU"), g->name, true);
            const std::wstring vendor = platform::GpuVendorName(g->vendorId);
            row(Tr(L"メーカー"), (vendor.empty() ? std::wstring() : vendor + L" ・ ") + std::format(L"0x{:04X} / 0x{:04X}", g->vendorId, g->deviceId));
            row(Tr(L"GPU のメモリ"), TrF(L"専用 {} ・ 共有 {}", Mb(g->dedicatedBytes), Mb(g->sharedBytes)));
            if (g->budgetBytes > 0) {
                row(Tr(L"このソフトが使う GPU のメモリ"), TrF(L"{} (使える量 {})", Mb(g->usedBytes), Mb(g->budgetBytes)));
                w::ProgressBar(c, {x + 10 + kLabelW, y + 3, std::min(240.f, width - 20 - kLabelW), 8},
                               static_cast<float>(static_cast<double>(g->usedBytes) / static_cast<double>(g->budgetBytes)));
                y += 14;
            }
            if (!g->driver.empty()) row(Tr(L"ドライバー"), g->driver);
            row(Tr(L"Direct3D の機能レベル"), g->featureLevel);
        } else {
            row(Tr(L"GPU"), Tr(L"(読めません)"));
        }
        gap();
    }

    contentH = y - top + 10;
    w::EndScroll(c, scrollId, view, contentH);  // (そのタブ自身のもの: 2026-11-19、つまみが別のタブのものだった)
}

}  // namespace rm::game_production
