#include "platform/Crash.h"

#include "platform/Shell.h"

#include "base/Utf.h"
#include "base/Version.h"

#include <dbghelp.h>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <format>
#include <fstream>
#include <mutex>
#include <system_error>

#pragma comment(lib, "dbghelp.lib")

namespace rm::platform {

namespace fs = std::filesystem;

namespace {

constexpr unsigned long kCppException = 0xE06D7363;  // MSVC の C++ の例外 (throw)
constexpr unsigned long kTerminate = 0xE0000001;     // terminate / abort (自分で付けた番号)
constexpr wchar_t kLastCrash[] = L"last_crash.txt";
constexpr int kKeepReports = 20;

// --- 呼び出しの列 --------------------------------------------------------------------------------
// x64 の関数の表 (.pdata) をたどる。DbgHelp の StackWalk と違い、確保もロックもしない。
void Walk(const CONTEXT& start, CrashStack& out) {
    out.count = 0;
    CONTEXT c = start;
    __try {
        while (out.count < CrashStack::kMax) {
            out.address[out.count++] = c.Rip;  // (0 番は 0 のこともある: null の関数を呼んだ)
            DWORD64 base = 0;
            const PRUNTIME_FUNCTION f = c.Rip ? RtlLookupFunctionEntry(c.Rip, &base, nullptr) : nullptr;
            if (!f) {  // 葉の関数か、命令の無い所を呼んだ: 戻り先はスタックの一番上
                if (!c.Rsp) break;
                c.Rip = *reinterpret_cast<const DWORD64*>(c.Rsp);
                c.Rsp += 8;
            } else {
                void* handler = nullptr;
                DWORD64 frame = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &handler, &frame, nullptr);
            }
            if (!c.Rip) break;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // スタックが壊れていた: そこまでの分を使う
    }
}

// --- C++ の例外の what() -------------------------------------------------------------------------
// MSVC の throw は、投げた物と「何の型として catch できるか」の表を例外の記録に入れる。
// その表に std::exception があれば what() を写し取る。
struct ThrowInfoRaw {
    uint32_t attributes;
    int32_t unwind, forwardCompat, catchableTypes;
};
struct CatchableTypeArrayRaw {
    int32_t count;
    int32_t types[1];
};
struct CatchableTypeRaw {
    uint32_t properties;
    int32_t type;
    int32_t mdisp, pdisp, vdisp;
    int32_t size, copy;
};
struct TypeDescriptorRaw {
    const void* vftable;
    void* spare;
    char name[1];
};

void CopyWhat(const EXCEPTION_RECORD& r, char* out, size_t cap) {
    if (r.ExceptionCode != kCppException || r.NumberParameters < 4) return;
    __try {
        const char* object = reinterpret_cast<const char*>(r.ExceptionInformation[1]);
        const auto* info = reinterpret_cast<const ThrowInfoRaw*>(r.ExceptionInformation[2]);
        const char* base = reinterpret_cast<const char*>(r.ExceptionInformation[3]);
        if (!object || !info || !base) return;
        const auto* list = reinterpret_cast<const CatchableTypeArrayRaw*>(base + info->catchableTypes);
        for (int i = 0; i < list->count && i < 16; ++i) {
            const auto* t = reinterpret_cast<const CatchableTypeRaw*>(base + list->types[i]);
            const auto* d = reinterpret_cast<const TypeDescriptorRaw*>(base + t->type);
            if (std::strcmp(d->name, ".?AVexception@std@@") != 0 || t->pdisp != -1) continue;
            const char* what = reinterpret_cast<const std::exception*>(object + t->mdisp)->what();
            if (what) strncpy_s(out, cap, what, _TRUNCATE);
            return;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = '\0';
    }
}

// --- 名前にする ----------------------------------------------------------------------------------
std::mutex& SymbolMutex() {
    static std::mutex m;  // (DbgHelp はスレッドを重ねられない)
    return m;
}

std::string ModuleName(uint64_t address, uint64_t* base) {
    HMODULE module = nullptr;
    *base = 0;
    if (!address || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                        reinterpret_cast<LPCWSTR>(address), &module)) {
        return {};
    }
    *base = reinterpret_cast<uint64_t>(module);
    wchar_t path[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(module, path, MAX_PATH);
    return n ? PathToUtf8(fs::path(std::wstring(path, n)).filename()) : std::string();
}

std::string Stamp() {
    SYSTEMTIME t{};
    GetLocalTime(&t);
    return std::format("{:04}{:02}{:02}_{:02}{:02}{:02}", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
}

// 古いレポートは消す (新しい方から kKeepReports 組を残す)。
void Prune(const fs::path& folder) {
    std::vector<fs::path> reports;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring name = it->path().filename().native();
        if (name.starts_with(L"crash_") && it->path().extension() == L".txt") reports.push_back(it->path());
    }
    if (reports.size() <= kKeepReports) return;
    std::sort(reports.begin(), reports.end());  // (名前は日時)
    for (size_t i = 0; i + kKeepReports < reports.size(); ++i) {
        fs::remove(reports[i], ec);
        fs::path dump = reports[i];
        fs::remove(dump.replace_extension(L".dmp"), ec);
    }
}

// --- ハンドラー ----------------------------------------------------------------------------------
CrashHandlerOptions* g_options = nullptr;  // (終わりまで持つ: 落ちるのは静的な物の後始末の中でもある)
std::mutex g_dialogMutex;
volatile LONG g_handling = 0;
volatile LONG g_written = 0;           // 記録を書き終えた (残りはダイアログだけ)
constexpr DWORD kWriteWaitMs = 30000;  // 記録を書くのを待つ上限

struct Report {
    EXCEPTION_POINTERS* pointers;
    CrashInfo info;
    DWORD thread;  // 落ちたスレッド
};

// 別のスレッドで書く (落ちたスレッドのスタックがもう無くてもよいように)。
DWORD WINAPI WriteThread(void* p) {
    const Report& r = *static_cast<Report*>(p);
    if (!g_options) return 0;
    const fs::path report = WriteCrashReport(g_options->folder, g_options->product, r.info, r.pointers, r.thread);
    if (report.empty()) return 0;
    std::ofstream last(g_options->folder / kLastCrash, std::ios::binary | std::ios::trunc);
    last << PathToUtf8(report);
    last.close();
    std::wstring dialog;
    {
        const std::lock_guard lock(g_dialogMutex);
        dialog = g_options->dialog;
    }
    InterlockedExchange(&g_written, 1);
    if (!dialog.empty()) {
        if (const size_t at = dialog.find(L"{}"); at != std::wstring::npos) dialog.replace(at, 2, report.native());
        MessageBoxW(nullptr, dialog.c_str(), g_options->product.c_str(), MB_OK | MB_ICONERROR | MB_TASKMODAL | MB_SETFOREGROUND);
    }
    return 0;
}

void Handle(EXCEPTION_POINTERS* p, unsigned long code) {
    if (InterlockedExchange(&g_handling, 1) != 0) return;  // (書いている間にまた落ちた: 何もしない)
    static Report report;
    report = {p, {}, GetCurrentThreadId()};
    if (p) {
        CaptureCrash(p, report.info);
    } else {
        CONTEXT c{};
        RtlCaptureContext(&c);
        report.info.code = code;
        Walk(c, report.info.stack);
    }
    HANDLE thread = CreateThread(nullptr, 0, &WriteThread, &report, 0, nullptr);
    if (thread) {
        // 記録を書くのは上限つきで待つ: ヒープの中で落ちたときは、このスレッドがヒープのロックを持った
        // ままなので、書く側 (確保をする) が永久に止まる - そのときは記録をあきらめて終わる
        // (2026-12-04: プロセスが終わらずに固まっていた)。ダイアログは、閉じるまで待つ。
        if (WaitForSingleObject(thread, kWriteWaitMs) == WAIT_TIMEOUT) {
            if (InterlockedCompareExchange(&g_written, 0, 0) == 0) TerminateProcess(GetCurrentProcess(), 3);
            WaitForSingleObject(thread, INFINITE);
        }
        CloseHandle(thread);
    }
}

LONG WINAPI Unhandled(EXCEPTION_POINTERS* p) {
    Handle(p, p && p->ExceptionRecord ? p->ExceptionRecord->ExceptionCode : 0);
    return EXCEPTION_EXECUTE_HANDLER;  // (プロセスはここで終わる)
}

[[noreturn]] void Die() {
    Handle(nullptr, kTerminate);
    TerminateProcess(GetCurrentProcess(), 3);
    std::abort();  // (ここへは来ない)
}

}  // namespace

void CaptureCrash(const EXCEPTION_POINTERS* p, CrashInfo& out) {
    out.code = 0;
    out.access = -1;
    out.target = 0;
    out.what[0] = '\0';
    out.stack.count = 0;
    if (!p || !p->ExceptionRecord || !p->ContextRecord) return;
    const EXCEPTION_RECORD& r = *p->ExceptionRecord;
    out.code = r.ExceptionCode;
    if ((r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION || r.ExceptionCode == EXCEPTION_IN_PAGE_ERROR) && r.NumberParameters >= 2) {
        out.access = static_cast<int>(r.ExceptionInformation[0]);
        out.target = r.ExceptionInformation[1];
    }
    CopyWhat(r, out.what, sizeof(out.what));
    Walk(*p->ContextRecord, out.stack);
}

std::string DescribeCrash(const CrashInfo& i) {
    switch (i.code) {
        case EXCEPTION_ACCESS_VIOLATION:
        case EXCEPTION_IN_PAGE_ERROR: {
            const char* how = i.access == 1 ? "書こう" : i.access == 8 ? "実行しよう" : "読もう";
            // (64 KB より下は、null のポインターから欄の分だけ進んだ所)
            if (i.target < 0x10000) return std::format("何も指していないポインター (null) の先を{}としました", how);
            return std::format("使えないアドレス (0x{:X}) を{}としました (消えた物を指すポインター、配列の外など)", i.target, how);
        }
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return "整数を 0 で割りました";
        case EXCEPTION_STACK_OVERFLOW: return "スタックがあふれました (終わらない再帰、大きすぎる配列の変数)";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return "実行できない命令に来ました";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "配列の外を使いました";
        case EXCEPTION_BREAKPOINT: return "ブレークポイントの命令に来ました (assert、__debugbreak)";
        case kCppException:
            return i.what[0] ? std::format("C++ の例外が投げられました: {}", i.what) : std::string("C++ の例外が投げられました (throw)");
        case kTerminate: return "C++ ランタイムがプログラムを止めました (terminate / abort)";
        default: return std::format("例外 0x{:08X}", i.code);
    }
}

std::vector<StackFrameText> SymbolizeStack(const CrashStack& stack) {
    std::vector<StackFrameText> out;
    if (stack.count <= 0) return out;
    const std::lock_guard lock(SymbolMutex());
    const HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
    // 毎回始め直す: スクリプトの DLL は入れ替わる。終われば PDB も放す (次のビルドが消せる)。
    // exe には .pdb の名前しか入っていない (/PDBALTPATH): いつもの探す場所に、exe のフォルダーを足す。
    // (モジュールを読み込む前に足すので、一覧は後で取る)
    const bool ready = SymInitializeW(process, nullptr, FALSE) != FALSE;
    if (ready) {
        std::vector<wchar_t> path(4096);
        if (!SymGetSearchPathW(process, path.data(), static_cast<DWORD>(path.size()))) path[0] = L'\0';
        const std::wstring places = std::wstring(path.data()) + L";" + ExeDirectory().native();
        SymSetSearchPathW(process, places.c_str());
        SymRefreshModuleList(process);
    }
    for (int i = 0; i < stack.count && i < CrashStack::kMax; ++i) {
        const uint64_t address = stack.address[i];
        StackFrameText f;
        uint64_t base = 0;
        f.module = ModuleName(address, &base);
        f.offset = base ? address - base : address;
        if (ready && address) {
            const DWORD64 look = i == 0 ? address : address - 1;  // (戻り先の 1 つ手前 = 呼んだ命令の行)
            alignas(SYMBOL_INFOW) char buffer[sizeof(SYMBOL_INFOW) + 512 * sizeof(wchar_t)] = {};
            auto* symbol = reinterpret_cast<SYMBOL_INFOW*>(buffer);
            symbol->SizeOfStruct = sizeof(SYMBOL_INFOW);
            symbol->MaxNameLen = 512;
            DWORD64 into = 0;
            if (SymFromAddrW(process, look, &into, symbol)) f.function = WideToUtf8(std::wstring_view(symbol->Name, symbol->NameLen));
            IMAGEHLP_LINEW64 line{};
            line.SizeOfStruct = sizeof(line);
            DWORD column = 0;
            if (SymGetLineFromAddrW64(process, look, &column, &line) && line.FileName) {
                f.file = WideToUtf8(line.FileName);
                f.line = static_cast<int>(line.LineNumber);
            }
        }
        out.push_back(std::move(f));
    }
    if (ready) SymCleanup(process);
    return out;
}

std::string FrameText(const StackFrameText& f) {
    if (!f.file.empty()) {
        const size_t slash = f.file.find_last_of("\\/");
        const std::string name = slash == std::string::npos ? f.file : f.file.substr(slash + 1);
        return std::format("{}({}){}{}", name, f.line, f.function.empty() ? "" : " ", f.function);
    }
    std::string at = std::format("{}+0x{:X}", f.module.empty() ? "?" : f.module, f.offset);
    if (!f.function.empty()) at += " " + f.function;
    return at;
}

fs::path WriteCrashReport(const fs::path& folder, const std::wstring& product, const CrashInfo& info, EXCEPTION_POINTERS* p, DWORD thread) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    const std::string name = "crash_" + Stamp();
    const fs::path text = folder / PathFromUtf8(name + ".txt");
    const fs::path dump = folder / PathFromUtf8(name + ".dmp");
    // 先にミニダンプ (Visual Studio で開くと、落ちた行と変数が見られる)。
    bool dumped = false;
    const HANDLE file = CreateFileW(dump.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei{thread ? thread : GetCurrentThreadId(), p, FALSE};
        const auto type = static_cast<MINIDUMP_TYPE>(MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo |
                                                     MiniDumpWithUnloadedModules);
        dumped = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, type, p ? &mei : nullptr, nullptr, nullptr) != FALSE;
        CloseHandle(file);
        if (!dumped) fs::remove(dump, ec);
    }
    std::ofstream out(text, std::ios::binary | std::ios::trunc);
    if (!out) return {};
    out << "\xEF\xBB\xBF";
    out << WideToUtf8(product) << " (RM Engine " << kEngineVersion << ") が止まりました\n";
    out << "日時: " << Stamp() << "\n";
    out << "何が起きたか: " << DescribeCrash(info) << " (0x" << std::format("{:08X}", info.code) << ")\n\n";
    out << "呼び出しの列 (上が落ちた所):\n";
    for (const StackFrameText& f : SymbolizeStack(info.stack)) {
        out << "  " << FrameText(f);
        if (!f.file.empty()) out << "    [" << f.file << "]";
        out << "\n";
    }
    if (dumped) out << "\n同じ名前の .dmp を Visual Studio で開くと、落ちた所の変数が見られます。\n";
    out.close();
    if (!out) return {};
    Prune(folder);
    return text;
}

void InstallCrashHandler(const CrashHandlerOptions& options) {
    if (g_options) {
        *g_options = options;
        return;
    }
    g_options = new CrashHandlerOptions(options);
    ULONG spare = 64 * 1024;
    SetThreadStackGuarantee(&spare);  // (スタックがあふれても、ここで使う分は残る)
    SetUnhandledExceptionFilter(&Unhandled);
    // C++ ランタイムが自分で止める道 (例外のフィルターを通らない)。
    std::set_terminate([] { Die(); });
    _set_purecall_handler([] { Die(); });
    _set_invalid_parameter_handler([](const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t) { Die(); });
    std::signal(SIGABRT, [](int) { Die(); });
}

void SetCrashDialogText(std::wstring dialog) {
    const std::lock_guard lock(g_dialogMutex);
    if (g_options) g_options->dialog = std::move(dialog);
}

fs::path TakeLastCrashReport(const fs::path& folder) {
    const fs::path mark = folder / kLastCrash;
    std::string line;
    {
        std::ifstream in(mark, std::ios::binary);
        if (!in) return {};
        std::getline(in, line);
    }
    std::error_code ec;
    fs::remove(mark, ec);
    return line.empty() ? fs::path() : PathFromUtf8(line);
}

}  // namespace rm::platform
