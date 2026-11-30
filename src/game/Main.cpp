// 書き出したゲームの入り口: 生成された main (editor/export) が、書き出し時の内容 (rm_game_image) を渡す。
// それ以外は game/Player.cpp。
//
//   <ゲーム>.exe --smoke           数フレーム描いて閉じる (書き出しの確認)
//   <ゲーム>.exe --wait-debugger   デバッガーをつなぐまで始めない (BeginPlay から止められる。docs/DEBUGGING.md 1-6)

#include "base/Utf.h"
#include "game/Player.h"
#include "platform/Crash.h"
#include "platform/Shell.h"
#include "platform/Win.h"

#include <cwchar>
#include <format>
#include <string>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR cmdLine, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool smoke = cmdLine && std::wcsstr(cmdLine, L"--smoke") != nullptr;
    const RmGameImage& image = *rm_game_image();
    const std::wstring title = rm::Utf8ToWide(image.title && *image.title ? image.title : "Game");
    // 落ちたら exe の隣に crash_….txt / .dmp を書く。
    rm::platform::InstallCrashHandler(
        {rm::platform::ExeDirectory(), title, smoke ? std::wstring() : std::wstring(L"ゲームが止まりました。\n記録: {}")});
    if (cmdLine && std::wcsstr(cmdLine, L"--wait-debugger") != nullptr && !IsDebuggerPresent()) {
        const std::wstring text = std::format(L"Visual Studio の「デバッグ > プロセスにアタッチ」で、プロセス {} をつないでから OK を押してください。\n"
                                              L"(そのまま OK を押すと、デバッガーなしで始めます)",
                                              GetCurrentProcessId());
        MessageBoxW(nullptr, text.c_str(), title.c_str(), MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
    }
    const int code = rm::game::Run(image, smoke);
    if (SUCCEEDED(hr)) CoUninitialize();
    return code;
}
