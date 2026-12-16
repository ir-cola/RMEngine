#include "platform/PenInput.h"

#include "base/Log.h"

#include <algorithm>
#include <atomic>

namespace rm::platform {

namespace {

std::atomic<int> g_api{static_cast<int>(PenApi::Auto)};

// --- WinTab (wintab32.dll)。SDK のヘッダーは使わず、要る分だけここに書く (WinTab 1.4 の仕様どおり) ---
using FIX32 = DWORD;
constexpr UINT kLcNameLen = 40;
struct LogContextW {
    WCHAR lcName[kLcNameLen];
    UINT lcOptions, lcStatus, lcLocks, lcMsgBase, lcDevice, lcPktRate;
    DWORD lcPktData, lcPktMode, lcMoveMask, lcBtnDnMask, lcBtnUpMask;
    LONG lcInOrgX, lcInOrgY, lcInOrgZ, lcInExtX, lcInExtY, lcInExtZ;
    LONG lcOutOrgX, lcOutOrgY, lcOutOrgZ, lcOutExtX, lcOutExtY, lcOutExtZ;
    FIX32 lcSensX, lcSensY, lcSensZ;
    BOOL lcSysMode;
    int lcSysOrgX, lcSysOrgY, lcSysExtX, lcSysExtY;
    FIX32 lcSysSensX, lcSysSensY;
};
struct Axis {
    LONG axMin, axMax;
    UINT axUnits;
    FIX32 axResolution;
};
constexpr UINT kWtiDefSysCtx = 4;
constexpr UINT kWtiDevices = 100;
constexpr UINT kDvcNPressure = 15;
constexpr UINT kCxoMessages = 0x0004;
constexpr DWORD kPkButtons = 0x0040;
constexpr DWORD kPkNormalPressure = 0x0400;
constexpr UINT kWtDefBase = 0x7FF0;
constexpr UINT kWtPacket = kWtDefBase + 0;
constexpr UINT kWtProximity = kWtDefBase + 5;
// lcPktData = PK_BUTTONS | PK_NORMAL_PRESSURE のときの 1 つのパケット (欄はビットの順)。
struct Packet {
    DWORD buttons;
    UINT normalPressure;
};

using WTInfoWFn = UINT(WINAPI*)(UINT, UINT, LPVOID);
using WTOpenWFn = HANDLE(WINAPI*)(HWND, LogContextW*, BOOL);
using WTCloseFn = BOOL(WINAPI*)(HANDLE);
using WTPacketFn = BOOL(WINAPI*)(HANDLE, UINT, LPVOID);
using WTOverlapFn = BOOL(WINAPI*)(HANDLE, BOOL);

struct WinTabDll {
    HMODULE dll = nullptr;
    WTInfoWFn info = nullptr;
    WTOpenWFn open = nullptr;
    WTCloseFn close = nullptr;
    WTPacketFn packet = nullptr;
    WTOverlapFn overlap = nullptr;  // (無くてもよい)
    bool ok = false;
};

// 1 回だけ探す (無い PC では何も起きない)。System32 からだけ読む (今のフォルダーの DLL は読まない)。
const WinTabDll& Dll() {
    static const WinTabDll d = [] {
        WinTabDll w;
        w.dll = LoadLibraryExW(L"wintab32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!w.dll) return w;
        w.info = reinterpret_cast<WTInfoWFn>(reinterpret_cast<void*>(GetProcAddress(w.dll, "WTInfoW")));
        w.open = reinterpret_cast<WTOpenWFn>(reinterpret_cast<void*>(GetProcAddress(w.dll, "WTOpenW")));
        w.close = reinterpret_cast<WTCloseFn>(reinterpret_cast<void*>(GetProcAddress(w.dll, "WTClose")));
        w.packet = reinterpret_cast<WTPacketFn>(reinterpret_cast<void*>(GetProcAddress(w.dll, "WTPacket")));
        w.overlap = reinterpret_cast<WTOverlapFn>(reinterpret_cast<void*>(GetProcAddress(w.dll, "WTOverlap")));
        w.ok = w.info && w.open && w.close && w.packet && w.info(0, 0, nullptr) != 0;
        if (w.ok) {
            log::Info("ペン: WinTab (wintab32.dll) があります");
        } else {
            log::Info("ペン: wintab32.dll はありますが使えません");
        }
        return w;
    }();
    return d;
}

}  // namespace

void SetPenApi(PenApi api) { g_api.store(static_cast<int>(api), std::memory_order_relaxed); }
PenApi GetPenApi() { return static_cast<PenApi>(g_api.load(std::memory_order_relaxed)); }

bool MouseMessageFromPen() {
    // ペン・タッチから作られたマウスのメッセージには、この印が付く (MI_WP_SIGNATURE)。0x80 はタッチ
    // (タッチはマウスとして使う: ペンのように自分では読まない)。
    return (static_cast<uint64_t>(GetMessageExtraInfo()) & 0xFFFFFF80u) == 0xFF515700u;
}

WinTab::~WinTab() { Close(); }

void WinTab::Open(HWND hwnd) {
    if (tried_) return;
    tried_ = true;
    const WinTabDll& d = Dll();
    if (!d.ok) return;
    LogContextW lc{};
    if (!d.info(kWtiDefSysCtx, 0, &lc)) return;
    lc.lcOptions |= kCxoMessages;
    lc.lcMsgBase = kWtDefBase;
    lc.lcPktData = kPkButtons | kPkNormalPressure;
    lc.lcPktMode = 0;  // 全部「今の値」
    lc.lcMoveMask = kPkButtons | kPkNormalPressure;
    lc.lcBtnDnMask = lc.lcBtnUpMask = 0xFFFFFFFF;
    Axis pressure{};
    if (d.info(kWtiDevices, kDvcNPressure, &pressure) && pressure.axMax > 0) maxPressure_ = static_cast<float>(pressure.axMax);
    ctx_ = d.open(hwnd, &lc, TRUE);
    if (ctx_) log::Info("ペン: WinTab を開きました (筆圧の最大 {})", static_cast<int>(maxPressure_));
}

void WinTab::BringToFront() {
    if (ctx_ && Dll().overlap) Dll().overlap(static_cast<HANDLE>(ctx_), TRUE);
}

void WinTab::Close() {
    if (ctx_ && Dll().ok) Dll().close(static_cast<HANDLE>(ctx_));
    ctx_ = nullptr;
}

bool WinTab::OnMessage(UINT m, WPARAM wp, LPARAM lp) {
    if (!ctx_) return false;
    if (m == kWtProximity) {
        if (LOWORD(lp) == 0) touching_ = false;  // ペンが離れた
        return true;
    }
    if (m != kWtPacket || reinterpret_cast<HANDLE>(lp) != static_cast<HANDLE>(ctx_)) return false;
    Packet p{};
    if (Dll().packet(static_cast<HANDLE>(ctx_), static_cast<UINT>(wp), &p)) {
        pressure_ = std::clamp(static_cast<float>(p.normalPressure) / maxPressure_, 0.f, 1.f);
        touching_ = (p.buttons & 1u) != 0 || p.normalPressure > 0;
        lastTick_ = GetTickCount64();
    }
    return true;
}

std::optional<float> WinTab::RecentPressure(uint64_t maxAgeMs) const {
    if (!ctx_ || !touching_ || GetTickCount64() - lastTick_ > maxAgeMs) return std::nullopt;
    return pressure_;
}

}  // namespace rm::platform
