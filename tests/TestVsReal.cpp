// 本物の Visual Studio 2022 で、デバッグの道具を通して確かめる (docs/DEBUGGING.md)。tools/check_vs_debug.ps1 が
// 用意したプロジェクトと書き出したゲームで走らせる (環境変数 RM_VS_PROJECT / RM_VS_GAME / RM_VS_ENGINE)。
// それが無いとき (ふつうの RMTests) は何もしない: Visual Studio の窓が開き、数分かかるため。
//
//   0. Visual Studio が開いていない: AttachVisualStudio が起動してつなぐ。--wait-debugger の待ちの窓は自分で閉じて始まる
//   1. 書き出したゲーム: デバッグ用 (最適化なし + Scripts.pdb) のスクリプトを入れ、ArrowMover.cpp にブレークポイントを
//      置いてから --wait-debugger で起動 → つなぐ → Tick で止まる (関数の名前とメンバーの値が読める) → 止まったまま
//      DetachVisualStudio で外す → ゲームは最後まで走る
//   2. エディター: プロジェクトを開き、外からつなぐ → スクリプトが最適化なしで作り直される → 外す → 元に戻る
//   3. Visual Studio の F5: Scripts.vcxproj のデバッグの設定で、エディターがデバッガーの下で始まる
// 操作は DTE (EnvDTE の IDispatch)。画面は押さない。

#include "Test.h"

#include "base/Utf.h"
#include "rm_engine/game_production/editor/ScriptBuild.h"
#include "rm_engine/game_production/editor/VsDebugger.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <wrl/client.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace rm;
using namespace rm::game_production;
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace {

fs::path Env(const char* name) {
    char* v = nullptr;
    size_t n = 0;
    if (_dupenv_s(&v, &n, name) != 0 || !v) return {};
    const fs::path p = PathFromUtf8(v);
    free(v);
    return p;
}

struct Var {
    VARIANT v;
    Var() { VariantInit(&v); }
    ~Var() { VariantClear(&v); }
    Var(const Var&) = delete;
    Var& operator=(const Var&) = delete;
};

VARIANT Str(const std::wstring& s) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_BSTR;
    v.bstrVal = SysAllocString(s.c_str());
    return v;
}
VARIANT Int(long n) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_I4;
    v.lVal = n;
    return v;
}
VARIANT Bool(bool b) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_BOOL;
    v.boolVal = b ? VARIANT_TRUE : VARIANT_FALSE;
    return v;
}

// `object.name(args)`。Visual Studio が忙しい間は待ってやり直す (30 秒まで)。args は呼んだ後に消す。
HRESULT Call(IDispatch* object, const wchar_t* name, WORD flags, std::vector<VARIANT> args = {}, VARIANT* out = nullptr) {
    HRESULT hr = E_POINTER;
    if (object) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (true) {
            LPOLESTR text = const_cast<LPOLESTR>(name);
            DISPID id = 0;
            hr = object->GetIDsOfNames(IID_NULL, &text, 1, LOCALE_USER_DEFAULT, &id);
            if (SUCCEEDED(hr)) {
                std::vector<VARIANT> reversed(args.rbegin(), args.rend());
                DISPPARAMS params{reversed.empty() ? nullptr : reversed.data(), nullptr, static_cast<UINT>(reversed.size()), 0};
                if (out) VariantClear(out);
                hr = object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, flags, &params, out, nullptr, nullptr);
            }
            if ((hr != RPC_E_CALL_REJECTED && hr != RPC_E_SERVERCALL_RETRYLATER) || std::chrono::steady_clock::now() > until) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    }
    for (VARIANT& a : args) VariantClear(&a);
    return hr;
}
ComPtr<IDispatch> Get(IDispatch* o, const wchar_t* name, std::vector<VARIANT> args = {}) {
    Var v;
    ComPtr<IDispatch> out;
    if (SUCCEEDED(Call(o, name, DISPATCH_PROPERTYGET | DISPATCH_METHOD, std::move(args), &v.v)) && v.v.vt == VT_DISPATCH) out = v.v.pdispVal;
    return out;
}
std::wstring Text(IDispatch* o, const wchar_t* name) {
    Var v;
    if (FAILED(Call(o, name, DISPATCH_PROPERTYGET, {}, &v.v))) return {};
    Var s;
    return SUCCEEDED(VariantChangeType(&s.v, &v.v, 0, VT_BSTR)) && s.v.bstrVal ? std::wstring(s.v.bstrVal) : std::wstring();
}
long Number(IDispatch* o, const wchar_t* name) {
    Var v;
    if (FAILED(Call(o, name, DISPATCH_PROPERTYGET, {}, &v.v))) return -1;
    Var n;
    return SUCCEEDED(VariantChangeType(&n.v, &v.v, 0, VT_I4)) ? n.v.lVal : -1;
}

// `solution` を開いている Visual Studio の DTE。
ComPtr<IDispatch> DteOf(const fs::path& solution) {
    ComPtr<IRunningObjectTable> table;
    ComPtr<IEnumMoniker> list;
    ComPtr<IBindCtx> bind;
    if (FAILED(GetRunningObjectTable(0, &table)) || FAILED(table->EnumRunning(&list)) || FAILED(CreateBindCtx(0, &bind))) return nullptr;
    ComPtr<IMoniker> moniker;
    while (list->Next(1, moniker.ReleaseAndGetAddressOf(), nullptr) == S_OK) {
        LPOLESTR name = nullptr;
        if (FAILED(moniker->GetDisplayName(bind.Get(), nullptr, &name)) || !name) continue;
        const bool vs = VsProcessOfMoniker(name) != 0;
        CoTaskMemFree(name);
        if (!vs) continue;
        ComPtr<IUnknown> object;
        ComPtr<IDispatch> dte;
        if (FAILED(table->GetObject(moniker.Get(), &object)) || FAILED(object.As(&dte))) continue;
        const ComPtr<IDispatch> s = Get(dte.Get(), L"Solution");
        if (s && SameFilePath(Text(s.Get(), L"FullName"), solution)) return dte;
    }
    return nullptr;
}

bool Debugged(HANDLE process) {
    BOOL on = FALSE;
    return CheckRemoteDebuggerPresent(process, &on) && on;
}

bool WaitFor(const std::function<bool()>& done, int seconds) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (std::chrono::steady_clock::now() < until) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    return done();
}

// `pid` のプロセスの、窓のクラスが `cls` の一番上の窓 (メッセージボックスは "#32770")。
HWND WindowOf(DWORD pid, const wchar_t* cls) {
    struct Find {
        DWORD pid;
        const wchar_t* cls;
        HWND found;
    } f{pid, cls, nullptr};
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            auto& f = *reinterpret_cast<Find*>(lp);
            DWORD owner = 0;
            GetWindowThreadProcessId(h, &owner);
            wchar_t name[64] = {};
            GetClassNameW(h, name, 64);
            if (owner == f.pid && IsWindowVisible(h) && (!f.cls || std::wstring_view(name) == f.cls)) {
                f.found = h;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&f));
    return f.found;
}

struct Child {
    PROCESS_INFORMATION pi{};
    bool started = false;
    bool Start(const fs::path& exe, const std::wstring& args, const fs::path& folder) {
        std::wstring cmd = L"\"" + exe.native() + L"\" " + args;
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        started = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(), &si, &pi) != FALSE;
        return started;
    }
    bool Exited(DWORD* code = nullptr) const {
        if (!started) return true;
        if (WaitForSingleObject(pi.hProcess, 0) != WAIT_OBJECT_0) return false;
        if (code) GetExitCodeProcess(pi.hProcess, code);
        return true;
    }
    ~Child() {
        if (!started) return;
        if (!Exited()) TerminateProcess(pi.hProcess, 99);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
};

std::string ReadText(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

struct Setup {
    fs::path project, game, engine;
    bool ok = false;
};
Setup TheSetup() {
    Setup s{Env("RM_VS_PROJECT"), Env("RM_VS_GAME"), Env("RM_VS_ENGINE")};
    s.ok = !s.project.empty() && !s.game.empty() && !s.engine.empty();
    return s;
}

ScriptBuildRequest RequestFor(const Setup& s) {
    ScriptBuildRequest r;
    r.project = s.project;
    r.engine = s.engine;
    r.sdk = {s.engine / L"Sdk"};
    r.projectFile = s.project / L"Project.rmpf";
#ifdef _DEBUG
    r.debug = true;
#endif
    return r;
}

struct Com {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~Com() {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};

// 書き出したゲームにデバッグ用のスクリプト (書き出しパネルの「デバッグ用」と同じビルド) を入れ、--wait-debugger で始める。
bool StartDebugGame(const Setup& setup, Child& game) {
    ScriptBuildRequest r = RequestFor(setup);
    r.forExport = true;
    r.debuggable = true;
    const ScriptBuildResult built = BuildScripts(r);
    for (const std::string& e : built.errors) std::printf("    %s\n", e.c_str());
    CHECK(built.ok && !built.pdb.empty());
    if (!built.ok || built.pdb.empty()) return false;
    std::error_code ec;
    fs::copy_file(built.dll, setup.game / L"Scripts.dll", fs::copy_options::overwrite_existing, ec);
    fs::copy_file(built.pdb, setup.game / L"Scripts.pdb", fs::copy_options::overwrite_existing, ec);
    CHECK(!ec);
    std::string why;
    CHECK(WriteScriptProject(RequestFor(setup), &why));
    fs::path exe;
    for (const auto& e : fs::directory_iterator(setup.game, ec)) {
        if (e.path().extension() == L".exe") exe = e.path();
    }
    CHECK(!exe.empty());
    if (exe.empty()) return false;
    fs::remove(setup.game / L"game.log", ec);
    CHECK(game.Start(exe, L"--wait-debugger --smoke", setup.game));
    // 待ちの窓が出て、ゲームはまだ始まっていない。
    const bool waiting = WaitFor([&] { return WindowOf(game.pi.dwProcessId, L"#32770") != nullptr; }, 20);
    CHECK(waiting && !fs::exists(setup.game / L"game.log"));
    return waiting;
}

}  // namespace

// Visual Studio が開いていない所から: 起動してソリューションを開き、つなぐ。待ちの窓は自分で閉じてゲームが始まる。
RM_TEST(VsReal_0_LaunchesVisualStudioAndAttaches) {
    const Setup setup = TheSetup();
    if (!setup.ok) return;
    const Com com;
    CHECK(DteOf(ScriptSolution(setup.project)) == nullptr);
    Child game;
    if (!StartDebugGame(setup, game)) return;
    const auto t0 = std::chrono::steady_clock::now();
    const VsResult attached = AttachVisualStudio(ScriptSolution(setup.project), game.pi.dwProcessId, {}, [](std::string text) { std::printf("    %s\n", text.c_str()); });
    std::printf("    つなぐ: %s (%.0f 秒)\n", attached.message.c_str(), std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    CHECK(attached.ok && Debugged(game.pi.hProcess));
    CHECK(WaitFor([&] { return fs::exists(setup.game / L"game.log"); }, 20));  // (待ちの窓が閉じて始まった)
    const VsResult detached = DetachVisualStudio(game.pi.dwProcessId, {});
    std::printf("    外す: %s\n", detached.message.c_str());
    CHECK(detached.ok || game.Exited());  // (--smoke はすぐ終わる: 終わっていれば外すものも無い)
    DWORD code = 1;
    CHECK(WaitFor([&] { return game.Exited(&code); }, 60) && code == 0);
    CHECK(ReadText(setup.game / L"game.log").find("コマ動きました") != std::string::npos);
}

// 開いている Visual Studio に、先にブレークポイントを置いておく → つなぐ → Tick で止まる (関数の名前とメンバーの値) →
// 止まったまま外す → ゲームは続きから最後まで走る。
RM_TEST(VsReal_1_ExportedGame_AttachBreakDetach) {
    const Setup setup = TheSetup();
    if (!setup.ok) return;
    const Com com;
    const fs::path sln = ScriptSolution(setup.project);
    const ComPtr<IDispatch> dte = DteOf(sln);
    CHECK(dte != nullptr);  // (VsReal_0 が開いたもの)
    if (!dte) return;
    const ComPtr<IDispatch> debugger = Get(dte.Get(), L"Debugger");
    const ComPtr<IDispatch> points = Get(debugger.Get(), L"Breakpoints");
    // ArrowMover.cpp の 14 行目 (Tick の中の const float x = …)。
    const fs::path source = ScriptsFolder(setup.project) / L"ArrowMover.cpp";
    CHECK(SUCCEEDED(Call(points.Get(), L"Add", DISPATCH_METHOD, {Str(L""), Str(source.native()), Int(14)})));
    Child game;
    if (!StartDebugGame(setup, game)) return;
    const VsResult attached = AttachVisualStudio(sln, game.pi.dwProcessId, {}, {});
    std::printf("    つなぐ: %s\n", attached.message.c_str());
    CHECK(attached.ok && Debugged(game.pi.hProcess));
    const bool stopped = WaitFor([&] { return Number(debugger.Get(), L"CurrentMode") == 2; }, 60);  // dbgBreakMode
    CHECK(stopped);
    if (stopped) {
        const ComPtr<IDispatch> frame = Get(debugger.Get(), L"CurrentStackFrame");
        const std::wstring function = Text(frame.Get(), L"FunctionName");
        const ComPtr<IDispatch> frames = Get(debugger.Get(), L"GetExpression", {Str(L"frames"), Bool(false), Int(5000)});
        const ComPtr<IDispatch> speed = Get(debugger.Get(), L"GetExpression", {Str(L"speed"), Bool(false), Int(5000)});
        const std::wstring framesValue = Text(frames.Get(), L"Value"), speedValue = Text(speed.Get(), L"Value");
        std::printf("    止まった所: %s ・ frames = %s ・ speed = %s\n", WideToUtf8(function).c_str(), WideToUtf8(framesValue).c_str(),
                    WideToUtf8(speedValue).c_str());
        CHECK(function.find(L"ArrowMover::Tick") != std::wstring::npos);
        CHECK(framesValue == L"1");  // (最適化なし: メンバーも見える。最初の Tick の ++frames の後)
        CHECK(speedValue.find(L"3") == 0);
    }
    // ブレークポイントを消し、止まったまま外す: ゲームは続きから動き、--smoke なので数フレームで自分で終わる。
    while (Number(points.Get(), L"Count") > 0) {
        const ComPtr<IDispatch> first = Get(points.Get(), L"Item", {Int(1)});
        if (!first || FAILED(Call(first.Get(), L"Delete", DISPATCH_METHOD))) break;
    }
    const VsResult detached = DetachVisualStudio(game.pi.dwProcessId, {});
    std::printf("    外す: %s\n", detached.message.c_str());
    CHECK(detached.ok);
    CHECK(game.Exited() || !Debugged(game.pi.hProcess));
    if (!detached.ok) Call(debugger.Get(), L"Go", DISPATCH_METHOD, {Bool(false)});
    DWORD code = 1;
    CHECK(WaitFor([&] { return game.Exited(&code); }, 60) && code == 0);
    CHECK(ReadText(setup.game / L"game.log").find("コマ動きました") != std::string::npos);
}

RM_TEST(VsReal_2_Editor_RebuildsWhenAttached) {
    const Setup setup = TheSetup();
    if (!setup.ok) return;
    const Com com;
    const fs::path log = Env("LOCALAPPDATA") / L"RM_Engine" / L"Logs" / L"editor.log";
    std::error_code ec;
    fs::remove(log, ec);  // (前に書いたものを読み違えない: エディターが作り直す)
    Child editor;
    CHECK(editor.Start(setup.engine / L"RM_Engine.exe", L"--project \"" + (setup.project / L"Project.rmpf").native() + L"\"", setup.engine));
    auto logHas = [&](const char* text, size_t from = 0) {
        const std::string t = ReadText(log);
        return t.size() > from && t.find(text, from) != std::string::npos;
    };
    CHECK(WaitFor([&] { return logHas("スクリプトを読みました"); }, 120));
    const size_t before = ReadText(log).size();
    const fs::path sln = ScriptSolution(setup.project);
    const VsResult attached = AttachVisualStudio(sln, editor.pi.dwProcessId, {}, {});
    std::printf("    つなぐ: %s\n", attached.message.c_str());
    CHECK(attached.ok && Debugged(editor.pi.hProcess));
    // 何も操作しない (エディターは描いていない) のに、つながったのを知って作り直し、入れ替える。
    CHECK(WaitFor([&] { return logHas("最適化なしで作り直します", before); }, 30));
    CHECK(WaitFor([&] { return logHas("デバッグ用: 最適化なし", before); }, 180));
    CHECK(WaitFor([&] { return logHas("スクリプトを読みました", before); }, 60));
    CHECK(IsDebuggableDll(LatestScriptDll(ScriptDllFolder(setup.project, RequestFor(setup).debug))));
    const size_t middle = ReadText(log).size();
    const VsResult detached = DetachVisualStudio(editor.pi.dwProcessId, {});
    std::printf("    外す: %s\n", detached.message.c_str());
    CHECK(detached.ok && WaitFor([&] { return !Debugged(editor.pi.hProcess); }, 20));
    CHECK(WaitFor([&] { return logHas("最適化ありに戻します", middle); }, 30));
    CHECK(WaitFor([&] { return logHas("スクリプトを読みました", middle); }, 180));
    CHECK(!IsDebuggableDll(LatestScriptDll(ScriptDllFolder(setup.project, RequestFor(setup).debug))));
    // 閉じる (保存するものは無い)。
    // 閉じる: エディターの × は Hub に戻り、Hub の × で終わる (外れた後も、ふつうに閉じられる)。
    const bool closed = WaitFor(
        [&] {
            if (editor.Exited()) return true;
            if (HWND w = WindowOf(editor.pi.dwProcessId, L"RMEngineWindow")) PostMessageW(w, WM_CLOSE, 0, 0);
            std::this_thread::sleep_for(std::chrono::seconds(2));
            return editor.Exited();
        },
        40);
    std::printf("    閉じる: %s\n", closed ? "Hub を経て終わった" : "閉じない");
    CHECK(closed);
}

RM_TEST(VsReal_3_F5_StartsTheEditorUnderTheDebugger) {
    const Setup setup = TheSetup();
    if (!setup.ok) return;
    const Com com;
    const fs::path sln = ScriptSolution(setup.project);
    const ComPtr<IDispatch> dte = DteOf(sln);
    CHECK(dte != nullptr);
    if (!dte) return;
    const ComPtr<IDispatch> debugger = Get(dte.Get(), L"Debugger");
    const fs::path log = Env("LOCALAPPDATA") / L"RM_Engine" / L"Logs" / L"editor.log";
    std::error_code ec;
    fs::remove(log, ec);
    // F5 (Debugger.Go): ソリューションを作ってから、Scripts.vcxproj のデバッグの設定のコマンドを始める。
    CHECK(SUCCEEDED(Call(debugger.Get(), L"Go", DISPATCH_METHOD, {Bool(false)})));
    const bool running = WaitFor([&] { return Number(debugger.Get(), L"CurrentMode") == 3; }, 300);  // dbgRunMode
    CHECK(running);
    if (running) {
        // (始めたばかりの間は名前がまだ空のことがある)
        std::wstring name;
        WaitFor(
            [&] {
                const ComPtr<IDispatch> list = Get(debugger.Get(), L"DebuggedProcesses");
                const ComPtr<IDispatch> first = list ? Get(list.Get(), L"Item", {Int(1)}) : nullptr;
                name = first ? Text(first.Get(), L"Name") : std::wstring();
                return !name.empty();
            },
            60);
        std::printf("    デバッガーの下で始まった: %s\n", WideToUtf8(name).c_str());
        CHECK(name.find(L"RM_Engine.exe") != std::wstring::npos);
        // 開いたのはこのプロジェクトで、始めからデバッガーがつながっているので最適化なしで作る。
        CHECK(WaitFor([&] { return ReadText(log).find("スクリプトを読みました") != std::string::npos; }, 180));
        CHECK(WaitFor([&] { return ReadText(log).find("デバッグ用: 最適化なし") != std::string::npos; }, 180));
        CHECK(SUCCEEDED(Call(debugger.Get(), L"Stop", DISPATCH_METHOD, {Bool(true)})));
    }
    // 終わり: テストが開いた Visual Studio を閉じる。
    Call(dte.Get(), L"Quit", DISPATCH_METHOD);
}
