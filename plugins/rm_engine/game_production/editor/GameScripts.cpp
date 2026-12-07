#include "rm_engine/game_production/editor/GameScripts.h"

#include "base/Log.h"
#include "editor/lang/Lang.h"
#include "base/Utf.h"
#include "editor/project/Project.h"
#include "platform/Shell.h"
#include "platform/Win.h"
#include "ui/Context.h"
#include "rm_engine/game_production/editor/ScriptBuild.h"
#include "rm_engine/game_production/editor/VsDebugger.h"

#include <shellapi.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <system_error>

namespace rm::game_production {

ScriptBuildRequest ScriptRequestFor(const editor::SoftwareHost& host) {
    ScriptBuildRequest r;
    r.project = host.GetProject().Root();
    r.engine = platform::ExeDirectory();
    r.sdk = {r.engine / L"Sdk"};
#ifdef _DEBUG
    r.debug = true;  // この exe と同じ C ランタイム (/MDd)
#endif
    r.projectFile = host.GetProject().file;
    return r;
}

namespace {


}  // namespace

void GameScripts::StartInput() {
    input_.Forget();
    world_.StartInput();
}

GameScripts::GameScripts(editor::SoftwareHost& host) : host_(host), module_(std::make_unique<ScriptModule>()) {
    world_.parts = ScriptApiParts(host.Registry());
    // キー、マウスのボタン、ゲームパッド: エディターのウィンドウのどれかが手前にあるときだけ
    // (書き出したゲームと同じ読み取り器)。
    world_.readInput = [this] {
        InputFrame f = input_.Read();
        // エディターの欄 (インスペクター・設定の窓・コンソール) に打っているキーはゲームのものではない。
        // 打っている間に押したキーは、離すまで落とす (欄を閉じた Enter が、次のフレームでゲームのボタンを押さない)。
        const bool typing = ui::Context::AnyTyping();
        for (size_t k = 0; k < f.keys.size(); ++k) {
            if (k == VK_LBUTTON || k == VK_RBUTTON || k == VK_MBUTTON || k == VK_XBUTTON1 || k == VK_XBUTTON2) continue;
            if (!f.keys[k]) {
                heldFromTyping_[k] = 0;
                continue;
            }
            if (typing) heldFromTyping_[k] = 1;
            if (heldFromTyping_[k]) f.keys[k] = 0;
        }
        if (!mouseInGame || !mouseInGame()) {
            DropMouseButtons(f);  // (ほかのパネルのクリックはゲームのものではない)
            f.wheel = 0;          // (その上で回したホイールも)
        }
        return f;
    };
    world_.vibrate = [this](int player, float low, float high, float seconds) { input_.Vibrate(player, low, high, seconds); };
    world_.registry = &host.Registry();
    world_.log = [](int level, std::string_view text) {
        if (level >= 2) {
            log::Error("スクリプト: {}", text);
        } else if (level == 1) {
            log::Warn("スクリプト: {}", text);
        } else {
            log::Info("スクリプト: {}", text);
        }
    };
    api_ = MakeScriptApi(world_);
    builtins_ = BuiltinScriptsOf(host.Registry());
    AttachBuiltins(*module_);
    debuggerWatch_ = std::jthread([wake = wake_.Signal()](std::stop_token stop) {
        std::mutex m;
        std::condition_variable_any cv;
        bool was = IsDebuggerPresent() != FALSE;
        while (!stop.stop_requested()) {
            std::unique_lock lock(m);
            cv.wait_for(lock, stop, std::chrono::seconds(1), [] { return false; });
            const bool now = IsDebuggerPresent() != FALSE;
            if (now != was) {
                was = now;
                wake();
            }
        }
    });
}

ScriptBuildRequest GameScripts::Request() const {
    ScriptBuildRequest r = ScriptRequestFor(host_);
    r.globals = globals_;
    // デバッガーがつながっている間は最適化なしで (エンジンが Debug なら、もともと最適化なし)。
    r.debuggable = wantDebuggable_ && !r.debug;
    return r;
}

void GameScripts::SetGlobals(const std::vector<GlobalVariable>& globals) {
    // ヘッダーにあるものだけが数える (名前と型: 初めの値は Play で読み、コンパイルはしない)。
    auto same = [](const std::vector<GlobalVariable>& a, const std::vector<GlobalVariable>& b) {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const GlobalVariable& x, const GlobalVariable& y) {
                   return x.name == y.name && x.type == y.type;
               });
    };
    if (same(globals, globals_)) return;
    globals_ = globals;
    globalsChangedAt_ = platform::NowSeconds();
}

void GameScripts::Open() {
    globalsChangedAt_ = -1;  // (Open が今の一覧のままヘッダーを書く)
    wantDebuggable_ = DebuggerAttached();  // (Visual Studio の F5 で始めた)
    const ScriptBuildRequest r = Request();
    std::string why;
    if (!WriteScriptProject(r, &why)) log::Warn("スクリプトの Visual Studio のプロジェクト: {}", why);
    const long long sources = ScriptSourcesTime(r.project);
    seenSources_ = sources;
    lastLook_ = platform::NowSeconds();
    const std::filesystem::path dll = LatestScriptDll(ScriptDllFolder(r.project, r.debug));
    if (sources != 0 && !dll.empty()) {
        if (auto m = LoadModule(dll)) Swap(std::move(m));
    }
    builtDebuggable_ = IsDebuggableDll(dll);
    if (sources == 0) return;
    // その後に書かれたものより前にビルドした (または一度もビルドしていない): 今ビルドする。
    std::error_code ec;
    const auto built = dll.empty() ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(dll, ec);
    if (dll.empty() || ec || built.time_since_epoch().count() < sources - 1000 || builtDebuggable_ != r.debuggable) Build();
}

void GameScripts::Build(bool rebuild) {
    if (building_) {
        again_ = true;
        rebuildNext_ = rebuildNext_ || rebuild;
        return;
    }
    building_ = true;
    again_ = false;
    ScriptBuildRequest r = Request();
    r.rebuild = rebuild || rebuildNext_;
    rebuildNext_ = false;
    if (r.rebuild) {
        log::Info("スクリプトをビルドし直しています (全部作り直します)…");
    } else {
        log::Info("スクリプトをビルドしています…");
    }
    worker_.Run([this, r](std::stop_token, const editor::Worker::Post& post) {
        ScriptBuildResult result = BuildScripts(r);
        post([this, result = std::move(result)] { Finished(result); });
    });
}

void GameScripts::Finished(const ScriptBuildResult& r) {
    building_ = false;
    using State = ScriptBuildOutcome::State;
    last_.state = r.noVisualStudio ? State::NoVisualStudio : r.nothingToBuild ? State::NothingToBuild : r.ok ? State::Ok : State::Failed;
    last_.summary = r.summary;
    last_.errors = r.errors;
    last_.at = platform::NowSeconds();
    if (r.noVisualStudio) {
        if (!toldNoVs_) log::Warn("{}", r.summary);
        toldNoVs_ = true;
    } else if (r.nothingToBuild) {
        if (module_->DllLoaded()) {
            log::Info("{}", r.summary);
            ready_ = std::filesystem::path();  // スクリプトがすべてなくなった: 何も使わない
        }
    } else if (r.ok) {
        log::Info("{}", r.summary);
        builtDebuggable_ = r.debuggable;
        ready_ = r.dll;
    } else {
        for (const std::string& e : r.errors) log::Error("{}", e);
        log::Error("{}", r.summary);
    }
    host_.Redraw();
    if (again_) Build();
}

void GameScripts::Reload() {
    const ScriptBuildRequest r = Request();
    const std::filesystem::path dll = LatestScriptDll(ScriptDllFolder(r.project, r.debug));
    if (dll.empty()) {
        log::Warn("読み込み直すスクリプトの DLL がありません (まだビルドしていません)");
        return;
    }
    log::Info("スクリプトを読み込み直します ({})", PathToUtf8(dll.filename()));
    ready_ = dll;
    host_.Redraw();
}

void GameScripts::OpenVisualStudio() {
    const std::filesystem::path sln = ScriptSolution(host_.GetProject().Root());
    std::string why;
    if (!WriteScriptProject(Request(), &why)) {
        log::Error("Visual Studio のプロジェクトを書けませんでした: {}", why);
        return;
    }
    // このフレームの後で (別のプログラムを開くのは描画中にしない)。
    editor::PostToUi([sln] {
        const auto r = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", sln.c_str(), nullptr, sln.parent_path().c_str(), SW_SHOWNORMAL));
        if (r <= 32) log::Error("Visual Studio で開けませんでした ({})。Visual Studio 2022 が入っているか確かめてください", PathToUtf8(sln));
    });
}

bool GameScripts::DebuggerAttached() const { return IsDebuggerPresent() != FALSE; }

void GameScripts::ToggleDebugger() {
    if (debuggerBusy_) return;
    const std::filesystem::path sln = ScriptSolution(host_.GetProject().Root());
    const bool detach = DebuggerAttached();
    if (!detach) {
        std::string why;
        if (!WriteScriptProject(Request(), &why)) {
            log::Error("Visual Studio のプロジェクトを書けませんでした: {}", why);
            return;
        }
        log::Info("Visual Studio のデバッガーをつないでいます…");
    }
    debuggerBusy_ = true;
    const DWORD pid = GetCurrentProcessId();
    debuggerWorker_.Run([this, sln, pid, detach](std::stop_token stop, const editor::Worker::Post& post) {
        const VsResult result = detach ? DetachVisualStudio(pid, stop)
                                       : AttachVisualStudio(sln, pid, stop, [&post](std::string text) { post([text] { log::Info("{}", text); }); });
        post([this, result] {
            debuggerBusy_ = false;
            if (result.ok) {
                log::Info("{}", result.message);
            } else {
                log::Warn("{}", result.message);
            }
            host_.Redraw();  // (次のフレームの Poll がスクリプトを作り直す)
        });
    });
    host_.Redraw();
}

void GameScripts::Poll(ui::Context& c) {
    const double now = platform::NowSeconds();
    const std::filesystem::path root = host_.GetProject().Root();
    // デバッガーがつながった / 外れた (どこからつないでも): 最適化なし / ありに作り直す。
    if (const bool attached = DebuggerAttached(); attached != wantDebuggable_) {
        wantDebuggable_ = attached;
        if (Request().debuggable != builtDebuggable_ && ScriptSourcesTime(root) != 0) {
            log::Info("{}", attached ? "デバッガーがつながったので、スクリプトを最適化なしで作り直します (Play 中なら ■ で入れ替わります)"
                                     : "デバッガーが外れたので、スクリプトを最適化ありに戻します");
            Build();
        }
    }
    // グローバル変数の名前か型が変わった: RmGlobals.h をもう一度 (Visual Studio が新しい名前を見る)、
    // スクリプトがあればビルドも - 一覧が 1 秒じっとしてから。
    if (globalsChangedAt_ >= 0) {
        if (now - globalsChangedAt_ < 1.0) {
            c.RequestAnimation();
        } else {
            globalsChangedAt_ = -1;
            std::string why;
            if (!WriteScriptProject(Request(), &why)) log::Warn("グローバル変数のヘッダー (RmGlobals.h): {}", why);
            std::vector<std::string> skipped;
            GlobalsHeader(globals_, &skipped);
            for (const std::string& n : skipped) {
                log::Warn("グローバル変数「{}」は Global::{} では使えない名前です (英字・数字・_。数字から始めない。同じ名前は 1 つ目だけ)", n, n);
            }
            if (ScriptSourcesTime(root) != 0) Build();
        }
    }
    if (now - lastAliveCheck_ >= 1.0) {
        // (Assets/Scripts は後からできる (Explorer で作った最初のスクリプト) こともあるし、消して
        // 作り直すこともある: 監視は古いフォルダを追うので、新しいフォルダで始め直す)
        lastAliveCheck_ = now;
        if (watching_ && watch_.Lost()) {
            watching_ = false;
            changedAt_ = now;  // (今ある状態を見る)
        }
        std::error_code ec;
        const std::filesystem::path folder = ScriptsFolder(root);
        if (!watching_ && std::filesystem::is_directory(folder, ec)) watching_ = watch_.Start(folder, true, wake_.Signal());
    }
    if (watching_) {
        if (watch_.Changed()) {
            while (watch_.Changed()) {
            }
            changedAt_ = now;
        }
        if (changedAt_ < 0) return;
        if (now - changedAt_ < 0.5) {
            c.RequestAnimation();  // (見るまで、次のフレームは入力なしで来る)
            return;
        }
        changedAt_ = -1;
    } else if (now - lastLook_ < 1.0) {
        return;  // (監視なし: フレームが来る間は 1 秒に 1 回見る)
    }
    lastLook_ = now;
    const long long sources = ScriptSourcesTime(root);
    if (sources == seenSources_) return;
    seenSources_ = sources;
    Build();
}

std::optional<std::filesystem::path> GameScripts::TakeReady(bool playing) {
    if (playing || !ready_) return std::nullopt;
    auto r = std::move(ready_);
    ready_.reset();
    return r;
}

void GameScripts::AttachBuiltins(ScriptModule& m) {
    for (const std::string& p : m.SetBuiltins(builtins_, api_)) log::Error("{}", p);
}

std::unique_ptr<ScriptModule> GameScripts::LoadModule(const std::filesystem::path& dll) {
    auto m = std::make_unique<ScriptModule>();
    AttachBuiltins(*m);
    if (dll.empty()) return m;
    std::string why;
    if (!m->Load(dll, api_, &why)) {
        log::Error("スクリプト: {}", why);
        return nullptr;
    }
    log::Info("スクリプトを読みました ({} 個: {})", m->Types().size(), PathToUtf8(dll.filename()));
    return m;
}

void GameScripts::Swap(std::unique_ptr<ScriptModule> next) {
    runner_.Reset();
    module_ = std::move(next);  // 古い DLL は今消える: その型は何も残ってはいけない
}

}  // namespace rm::game_production
