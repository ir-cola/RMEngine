// Visual Studio を外から操る (EnvDTE)。型ライブラリは使わず、IDispatch の名前で呼ぶ:
//   DTE.Solution.FullName
//   DTE.Debugger.LocalProcesses   (Count / Item(i) / ProcessID / Attach())
//   DTE.Debugger.DebuggedProcesses (Count / Item(i) / ProcessID / Detach(false))
// Visual Studio が忙しい (起動の途中、ダイアログが出ている) と呼び出しは断られる
// (RPC_E_CALL_REJECTED): 少し待ってもう一度。

#include "rm_engine/game_production/editor/VsDebugger.h"

#include "base/Utf.h"
#include "platform/Process.h"
#include "platform/Win.h"

#include <objbase.h>
#include <oleauto.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")

namespace rm::game_production {

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kMoniker[] = L"!VisualStudio.DTE.17.0:";
constexpr auto kWaitStep = std::chrono::milliseconds(500);

struct Com {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ~Com() {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};

struct Value {
    VARIANT v;
    Value() { VariantInit(&v); }
    Value(const Value&) = delete;
    Value& operator=(const Value&) = delete;
    ~Value() { VariantClear(&v); }
};

bool Busy(HRESULT hr) { return hr == RPC_E_CALL_REJECTED || hr == RPC_E_SERVERCALL_RETRYLATER; }

// `object.name(args)` (args は前から順)。忙しければ 30 秒まで待つ。
HRESULT Call(IDispatch* object, const wchar_t* name, WORD flags, std::vector<VARIANT> args, VARIANT* out, std::stop_token stop) {
    if (!object) return E_POINTER;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (true) {
        LPOLESTR text = const_cast<LPOLESTR>(name);
        DISPID id = 0;
        HRESULT hr = object->GetIDsOfNames(IID_NULL, &text, 1, LOCALE_USER_DEFAULT, &id);
        if (SUCCEEDED(hr)) {
            std::vector<VARIANT> reversed(args.rbegin(), args.rend());  // (Invoke は後ろから)
            DISPPARAMS params{reversed.empty() ? nullptr : reversed.data(), nullptr, static_cast<UINT>(reversed.size()), 0};
            if (out) VariantClear(out);
            hr = object->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, flags, &params, out, nullptr, nullptr);
        }
        if (!Busy(hr) || stop.stop_requested() || std::chrono::steady_clock::now() > until) return hr;
        std::this_thread::sleep_for(kWaitStep);
    }
}

ComPtr<IDispatch> Get(IDispatch* object, const wchar_t* name, std::stop_token stop) {
    Value v;
    ComPtr<IDispatch> out;
    if (SUCCEEDED(Call(object, name, DISPATCH_PROPERTYGET, {}, &v.v, stop)) && v.v.vt == VT_DISPATCH) out = v.v.pdispVal;
    return out;
}

long Number(IDispatch* object, const wchar_t* name, std::stop_token stop) {
    Value v;
    if (FAILED(Call(object, name, DISPATCH_PROPERTYGET, {}, &v.v, stop))) return 0;
    Value n;
    return SUCCEEDED(VariantChangeType(&n.v, &v.v, 0, VT_I4)) ? n.v.lVal : 0;
}

std::wstring Text(IDispatch* object, const wchar_t* name, std::stop_token stop) {
    Value v;
    if (FAILED(Call(object, name, DISPATCH_PROPERTYGET, {}, &v.v, stop)) || v.v.vt != VT_BSTR || !v.v.bstrVal) return {};
    return std::wstring(v.v.bstrVal, SysStringLen(v.v.bstrVal));
}

// 集まり (Count と 1 から始まる Item) の中で、ProcessID が `pid` のもの。
ComPtr<IDispatch> ProcessIn(IDispatch* processes, unsigned long pid, std::stop_token stop) {
    const long count = Number(processes, L"Count", stop);
    for (long i = 1; i <= count && !stop.stop_requested(); ++i) {
        VARIANT index;
        VariantInit(&index);
        index.vt = VT_I4;
        index.lVal = i;
        Value item;
        if (FAILED(Call(processes, L"Item", DISPATCH_METHOD | DISPATCH_PROPERTYGET, {index}, &item.v, stop)) || item.v.vt != VT_DISPATCH) continue;
        if (static_cast<unsigned long>(Number(item.v.pdispVal, L"ProcessID", stop)) == pid) return item.v.pdispVal;
    }
    return nullptr;
}

struct Instance {
    unsigned long pid = 0;
    ComPtr<IDispatch> dte;
};

// 今動いている Visual Studio 2022。
std::vector<Instance> RunningInstances() {
    std::vector<Instance> out;
    ComPtr<IRunningObjectTable> table;
    ComPtr<IEnumMoniker> list;
    ComPtr<IBindCtx> bind;
    if (FAILED(GetRunningObjectTable(0, &table)) || FAILED(table->EnumRunning(&list)) || FAILED(CreateBindCtx(0, &bind))) return out;
    ComPtr<IMoniker> moniker;
    while (list->Next(1, moniker.ReleaseAndGetAddressOf(), nullptr) == S_OK) {
        LPOLESTR name = nullptr;
        if (FAILED(moniker->GetDisplayName(bind.Get(), nullptr, &name)) || !name) continue;
        const unsigned long pid = VsProcessOfMoniker(name);
        CoTaskMemFree(name);
        if (pid == 0) continue;
        ComPtr<IUnknown> object;
        Instance in;
        in.pid = pid;
        if (SUCCEEDED(table->GetObject(moniker.Get(), &object)) && SUCCEEDED(object.As(&in.dte))) out.push_back(std::move(in));
    }
    return out;
}

ComPtr<IDispatch> WithSolution(const fs::path& solution, std::stop_token stop) {
    for (const Instance& in : RunningInstances()) {
        const ComPtr<IDispatch> s = Get(in.dte.Get(), L"Solution", stop);
        if (!s) continue;
        const std::wstring file = Text(s.Get(), L"FullName", stop);
        if (!file.empty() && SameFilePath(fs::path(file), solution)) return in.dte;
    }
    return nullptr;
}

bool Launch(const fs::path& devenv, const fs::path& solution) {
    std::wstring cmd = L"\"" + devenv.native() + L"\" \"" + solution.native() + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    // (platform::RunProcess は使わない: あれは終わりに子を全部止める。Visual Studio は開いたままにする)
    if (!CreateProcessW(devenv.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, solution.parent_path().c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

}  // namespace

unsigned long VsProcessOfMoniker(const std::wstring& name) {
    const std::wstring_view prefix = kMoniker;
    if (name.size() <= prefix.size() || std::wstring_view(name).substr(0, prefix.size()) != prefix) return 0;
    unsigned long pid = 0;
    for (size_t i = prefix.size(); i < name.size(); ++i) {
        if (name[i] < L'0' || name[i] > L'9' || pid > 100000000ul) return 0;
        pid = pid * 10 + static_cast<unsigned long>(name[i] - L'0');
    }
    return pid;
}

bool SameFilePath(const fs::path& a, const fs::path& b) {
    if (a.empty() || b.empty()) return false;
    const std::wstring x = a.lexically_normal().make_preferred().native(), y = b.lexically_normal().make_preferred().native();
    return CompareStringOrdinal(x.c_str(), static_cast<int>(x.size()), y.c_str(), static_cast<int>(y.size()), TRUE) == CSTR_EQUAL;
}

fs::path FindDevenv() {
    wchar_t pf[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"ProgramFiles(x86)", pf, MAX_PATH)) return {};
    const fs::path vswhere = fs::path(pf) / L"Microsoft Visual Studio" / L"Installer" / L"vswhere.exe";
    std::error_code ec;
    if (!fs::exists(vswhere, ec)) return {};
    std::string error;
    const std::wstring cmd = L"\"" + vswhere.native() + L"\" -latest -version [17.0,18.0) -property productPath -utf8 -nologo";
    const platform::ProcessResult r = platform::RunProcess(cmd, {}, {}, &error);
    if (!r.started || r.exitCode != 0) return {};
    const std::string first = r.output.substr(0, r.output.find_first_of("\r\n"));
    if (first.empty()) return {};
    const fs::path p = PathFromUtf8(first);
    return fs::exists(p, ec) ? p : fs::path();
}

VsResult AttachVisualStudio(const fs::path& solution, unsigned long pid, std::stop_token stop, const std::function<void(std::string)>& progress) {
    const Com com;
    VsResult out;
    ComPtr<IDispatch> dte = WithSolution(solution, stop);
    if (!dte) {
        const fs::path devenv = FindDevenv();
        if (devenv.empty()) {
            out.message = "Visual Studio 2022 が見つからないので、デバッガーをつなげません";
            return out;
        }
        if (!Launch(devenv, solution)) {
            out.message = std::format("Visual Studio を起動できませんでした (エラー {})", GetLastError());
            return out;
        }
        if (progress) progress("Visual Studio を起動しています。ソリューションが開いたらつなぎます…");
        const auto until = std::chrono::steady_clock::now() + std::chrono::minutes(3);
        while (!dte && !stop.stop_requested() && std::chrono::steady_clock::now() < until) {
            std::this_thread::sleep_for(kWaitStep);
            dte = WithSolution(solution, stop);
        }
        if (!dte) {
            out.message = "Visual Studio がソリューションを開くのを待ちきれませんでした (サインインなどの窓が出ていないか確かめて、もう一度)";
            return out;
        }
    }
    // 開いた直後は、デバッガーの用意ができるまで少し失敗する: 何度か試す。
    HRESULT hr = E_FAIL;
    for (int attempt = 0; attempt < 20 && !stop.stop_requested(); ++attempt) {
        const ComPtr<IDispatch> debugger = Get(dte.Get(), L"Debugger", stop);
        const ComPtr<IDispatch> processes = debugger ? Get(debugger.Get(), L"LocalProcesses", stop) : nullptr;
        const ComPtr<IDispatch> mine = processes ? ProcessIn(processes.Get(), pid, stop) : nullptr;
        if (mine) {
            hr = Call(mine.Get(), L"Attach", DISPATCH_METHOD, {}, nullptr, stop);
            if (SUCCEEDED(hr)) {
                out.ok = true;
                out.message = "Visual Studio のデバッガーをつなぎました。スクリプトにブレークポイントを置けます";
                return out;
            }
        }
        std::this_thread::sleep_for(kWaitStep);
    }
    out.message = std::format("Visual Studio をつなげませんでした (0x{:08X})。エディターと Visual Studio の片方だけを管理者として"
                              "実行していないか確かめるか、Visual Studio の デバッグ > プロセスにアタッチ から選んでください",
                              static_cast<unsigned long>(hr));
    return out;
}

VsResult DetachVisualStudio(unsigned long pid, std::stop_token stop) {
    const Com com;
    VsResult out;
    for (const Instance& in : RunningInstances()) {
        const ComPtr<IDispatch> debugger = Get(in.dte.Get(), L"Debugger", stop);
        const ComPtr<IDispatch> processes = debugger ? Get(debugger.Get(), L"DebuggedProcesses", stop) : nullptr;
        const ComPtr<IDispatch> mine = processes ? ProcessIn(processes.Get(), pid, stop) : nullptr;
        if (!mine) continue;
        VARIANT wait;
        VariantInit(&wait);
        wait.vt = VT_BOOL;
        wait.boolVal = VARIANT_FALSE;
        if (SUCCEEDED(Call(mine.Get(), L"Detach", DISPATCH_METHOD, {wait}, nullptr, stop))) {
            out.ok = true;
            out.message = "デバッガーを外しました";
            return out;
        }
    }
    out.message = "デバッガーを外せませんでした。Visual Studio の デバッグ > すべてデタッチ を使ってください";
    return out;
}

}  // namespace rm::game_production
