// Xbox のものでないパッド - Sony の DualShock 4 / DualSense、任天堂の Switch の Pro コントローラー、
// ほか - を Windows.Gaming.Input で読む (Windows 10 から。C++/WinRT は Windows SDK に入っている: 外から
// 持ってくるものは無い)。生のまま (RawGameController: ボタン・スイッチ・軸) 読み、共通の場所へは
// Input.cpp の表が入れる。Xbox のパッドは XInput のもの (Input.cpp): ここでは飛ばす。
//
// パッドの一覧は Windows の知らせ (つないだ / 抜いた) から作り、ロックの後ろに持つ (知らせは別の
// スレッドに来る)。プログラムの終わりまで持つ (壊さない: Windows の部品より後にパッドを手放すと
// 落ちることがあるため)。

#include "rm_engine/game_production/runtime/Input.h"

#include "base/Utf.h"
#include "platform/Win.h"

#include <winrt/Windows.Devices.Power.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Gaming.Input.h>
#include <winrt/Windows.System.Power.h>

#include <algorithm>
#include <memory>
#include <mutex>

// C++/WinRT が呼ぶ Windows の関数 (RoGetActivationFactory ...)。静的ライブラリがこれを、書き出した
// ゲームのリンクにも運ぶ。
#pragma comment(lib, "windowsapp.lib")

namespace rm::game_production {

namespace {

namespace wgi = winrt::Windows::Gaming::Input;

struct Pads {
    std::mutex lock;
    std::vector<wgi::RawGameController> list;
    bool tried = false, ok = false;
};

Pads& State() {
    static Pads* pads = new Pads;  // (壊さない: 上のとおり)
    return *pads;
}

void Add(const wgi::RawGameController& c) {
    Pads& p = State();
    std::lock_guard<std::mutex> g(p.lock);
    if (std::find(p.list.begin(), p.list.end(), c) == p.list.end()) p.list.push_back(c);
}

// 最初の 1 回: 知らせを受け、今あるパッドを入れる。false: Windows.Gaming.Input が無い。
// (読むスレッドは COM を始めている: エディターもゲームも UI のスレッドで CoInitializeEx する)
bool Start(Pads& s) {
    if (s.tried) return s.ok;
    s.tried = true;
    try {
        wgi::RawGameController::RawGameControllerAdded([](const auto&, const wgi::RawGameController& c) { Add(c); });
        wgi::RawGameController::RawGameControllerRemoved([](const auto&, const wgi::RawGameController& c) {
            Pads& p = State();
            std::lock_guard<std::mutex> g(p.lock);
            std::erase(p.list, c);
        });
        for (const wgi::RawGameController& c : wgi::RawGameController::RawGameControllers()) Add(c);
        s.ok = true;
    } catch (...) {
        s.ok = false;
    }
    return s.ok;
}

// 電池 (0 空 .. 3 満タン。XInput の BATTERY_LEVEL と同じ段)。-1: 有線、または分からない。
int Battery(const wgi::RawGameController& c) {
    const winrt::Windows::Devices::Power::BatteryReport r = c.TryGetBatteryReport();
    if (!r || r.Status() == winrt::Windows::System::Power::BatteryStatus::NotPresent) return -1;
    const auto remaining = r.RemainingCapacityInMilliwattHours();
    const auto full = r.FullChargeCapacityInMilliwattHours();
    if (!remaining || !full || full.Value() <= 0) return -1;
    const double ratio = static_cast<double>(remaining.Value()) / static_cast<double>(full.Value());
    return std::clamp(static_cast<int>(ratio * 3.0 + 0.5), 0, 3);
}

}  // namespace

bool ReadRawPads(std::vector<RawPad>& out, bool withBattery) {
    out.clear();
    Pads& s = State();
    if (!Start(s)) return false;
    std::vector<wgi::RawGameController> list;
    {
        std::lock_guard<std::mutex> g(s.lock);
        list = s.list;
    }
    for (const wgi::RawGameController& c : list) {
        try {
            // Xbox のパッド (と、XInput で読める互換のパッド): XInput が読む。
            if (c.HardwareVendorId() == 0x045E || wgi::Gamepad::FromGameController(c)) continue;
            RawPad p;
            p.vendor = c.HardwareVendorId();
            p.product = c.HardwareProductId();
            p.name = WideToUtf8(std::wstring_view(c.DisplayName()));
            p.id = WideToUtf8(std::wstring_view(c.NonRoamableId()));
            const size_t buttons = static_cast<size_t>(std::max(0, c.ButtonCount()));
            const size_t switches = static_cast<size_t>(std::max(0, c.SwitchCount()));
            const size_t axes = static_cast<size_t>(std::max(0, c.AxisCount()));
            std::unique_ptr<bool[]> b(new bool[std::max<size_t>(1, buttons)]());
            std::vector<wgi::GameControllerSwitchPosition> sw(switches);
            p.axes.assign(axes, 0.5);
            c.GetCurrentReading(winrt::array_view<bool>(b.get(), b.get() + buttons), sw, p.axes);
            p.buttons.resize(buttons);
            for (size_t i = 0; i < buttons; ++i) p.buttons[i] = b[i] ? 1 : 0;
            p.hat = sw.empty() ? 0 : static_cast<int>(sw[0]);
            if (withBattery) p.battery = Battery(c);
            out.push_back(std::move(p));
        } catch (...) {
            // (読んでいる間に抜かれた: 次は一覧に無い)
        }
    }
    return true;
}

}  // namespace rm::game_production
