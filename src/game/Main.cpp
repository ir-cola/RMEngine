// 書き出したゲームの入り口: 生成された main (editor/export) が、書き出し時の内容 (rm_game_image) を渡す。
// それ以外は game/Player.cpp。
//
//   <ゲーム>.exe --smoke           数フレーム描いて閉じる (書き出しの確認)
//   <ゲーム>.exe --bench N         見えない窓で N コマの重さを計って game.log に書き、閉じる (tools/bench_game.ps1)
//   <ゲーム>.exe --wait-debugger   デバッガーをつなぐまで始めない (つながると自分で始まる。BeginPlay から止められる。
//                                  docs/DEBUGGING.md 1-6)

#include "base/Utf.h"
#include "game/Player.h"
#include "platform/Crash.h"
#include "platform/Shell.h"
#include "platform/Win.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cwchar>
#include <format>
#include <string>
#include <thread>

namespace {

// --wait-debugger: デバッガーがつながるまで待つ窓。つながったら自分で閉じて始める (OK: デバッガーなしで始める)。
void WaitForDebugger(const std::wstring& title) {
    const DWORD ui = GetCurrentThreadId();
    std::atomic<bool> done{false};
    std::thread watch([&] {
        while (!done) {
            if (IsDebuggerPresent()) {
                // (このスレッドの窓のうちの、メッセージボックス。その唯一のボタンは IDCANCEL の番号)
                EnumThreadWindows(
                    ui,
                    [](HWND h, LPARAM) -> BOOL {
                        wchar_t name[16] = {};
                        GetClassNameW(h, name, 16);
                        if (std::wstring_view(name) == L"#32770") PostMessageW(h, WM_COMMAND, IDCANCEL, 0);
                        return TRUE;
                    },
                    0);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });
    const std::wstring text = std::format(L"Visual Studio の「デバッグ > プロセスにアタッチ」で、プロセス {} をつないでください。つながると自動で始まります。\n"
                                          L"(OK を押すと、デバッガーなしで始めます)",
                                          GetCurrentProcessId());
    MessageBoxW(nullptr, text.c_str(), title.c_str(), MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
    done = true;
    watch.join();
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR cmdLine, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool smoke = cmdLine && std::wcsstr(cmdLine, L"--smoke") != nullptr;
    int bench = 0;
    if (const wchar_t* b = cmdLine ? std::wcsstr(cmdLine, L"--bench ") : nullptr) bench = std::max(0, _wtoi(b + 8));
    const RmGameImage& image = *rm_game_image();
    const std::wstring title = rm::Utf8ToWide(image.title && *image.title ? image.title : "Game");
    // 落ちたら exe の隣に crash_….txt / .dmp を書く。
    rm::platform::InstallCrashHandler(
        {rm::platform::ExeDirectory(), title, smoke || bench > 0 ? std::wstring() : std::wstring(L"ゲームが止まりました。\n記録: {}")});
    if (cmdLine && std::wcsstr(cmdLine, L"--wait-debugger") != nullptr && !IsDebuggerPresent()) WaitForDebugger(title);
    const int code = rm::game::Run(image, smoke, bench);
    if (SUCCEEDED(hr)) CoUninitialize();
    return code;
}
