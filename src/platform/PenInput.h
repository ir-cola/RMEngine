#pragma once
// ペンタブ・液タブの筆圧 (docs/PAINT.md 6 章)。2 つの読み方がある:
//
//   Windows Ink (WM_POINTER)  Windows 8 からの標準。ペンが WM_POINTERUPDATE を送る。XP-Pen・Wacom のドライバーの
//                             「Windows Ink」がオン (既定) のとき・Surface などのペン。読むのはウィンドウ (ScreenWindow)
//   WinTab                    Wacom が作った昔からの仕組み。ドライバーが wintab32.dll を入れる。ここ (WinTab) が
//                             実行時にその DLL を探して開く (無ければ何もしない。SDK もヘッダーも要らない)
//
// どちらを使うかはオプション「ペンの読み方」(SetPenApi)。自動: ペンの WM_POINTER が来ればその筆圧、来ない (ペンがマウス
// として届く) ときは 0.1 秒以内の WinTab の筆圧。ペンとマウスのどちらを点にするかは ui/PenRouter が決める。

#include "platform/Win.h"

#include <cstdint>
#include <optional>

namespace rm::platform {

enum class PenApi { Auto, WindowsInk, WinTab };
void SetPenApi(PenApi api);
PenApi GetPenApi();

// このメッセージ (WM_MOUSEMOVE / WM_LBUTTONDOWN ...) が、ペンから Windows が作ったマウスのものか
// (GetMessageExtraInfo の印。タッチのものは false)。そうなら同じ点がペンとして先に届いている。
bool MouseMessageFromPen();

// 1 つのウィンドウの WinTab の窓口。
class WinTab {
public:
    WinTab() = default;
    ~WinTab();
    WinTab(const WinTab&) = delete;
    WinTab& operator=(const WinTab&) = delete;

    // ドライバーがあれば開く (2 回目からは何もしない。開けなかったら次も試さない)。
    void Open(HWND hwnd);
    void Close();
    // このアプリに戻ってきた: この窓の WinTab をいちばん上に (ペンの点がほかのアプリの窓口へ行かないように)。
    void BringToFront();
    bool IsOpen() const { return ctx_ != nullptr; }
    // WinTab のメッセージなら読んで true。
    bool OnMessage(UINT m, WPARAM wp, LPARAM lp);
    // 最近 (`maxAgeMs` 以内) 届いた、ペンが触れている間の筆圧 (0..1)。無ければ nullopt。
    std::optional<float> RecentPressure(uint64_t maxAgeMs = 100) const;

private:
    void* ctx_ = nullptr;  // HCTX
    bool tried_ = false;
    float maxPressure_ = 1023;
    float pressure_ = 0;
    bool touching_ = false;
    uint64_t lastTick_ = 0;
};

}  // namespace rm::platform
