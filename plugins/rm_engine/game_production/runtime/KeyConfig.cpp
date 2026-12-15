#include "rm_engine/game_production/runtime/KeyConfig.h"

#include "rm_engine/game_production/runtime/Input.h"

#include <algorithm>

namespace rm::game_production {

namespace {

float Sign(float v) { return v < 0 ? -1.0f : 1.0f; }

// スティックの軸の 2 つの向き (- 側、+ 側)。
struct StickWays {
    InputControl axis, minus, plus;
};
constexpr StickWays kStickWays[] = {
    {InputControl::PadLeftStickX, InputControl::PadLeftStickLeft, InputControl::PadLeftStickRight},
    {InputControl::PadLeftStickY, InputControl::PadLeftStickDown, InputControl::PadLeftStickUp},
    {InputControl::PadRightStickX, InputControl::PadRightStickLeft, InputControl::PadRightStickRight},
    {InputControl::PadRightStickY, InputControl::PadRightStickDown, InputControl::PadRightStickUp},
};

}  // namespace

bool DeviceOf(InputControl c, BindDevice* out) {
    const int v = static_cast<int>(c);
    BindDevice d;
    if (v > 0 && v < 256) {
        d = BindDevice::Keys;
    } else if (v >= kPadControlBase && v < kPadControlBase + static_cast<int>(kPadControls)) {
        d = BindDevice::Pad;
    } else {
        return false;
    }
    if (out) *out = d;
    return true;
}

bool IsStickAxis(InputControl c) {
    return std::ranges::any_of(kStickWays, [&](const StickWays& s) { return s.axis == c; });
}

InputControl AsButton(InputControl c, float direction) {
    for (const StickWays& s : kStickWays) {
        if (s.axis == c) return direction < 0 ? s.minus : s.plus;
    }
    return c;
}

int RowBindingIndex(const InputAction& a, float direction, BindDevice device) {
    const float want = Sign(direction);
    for (size_t i = 0; i < a.bindings.size(); ++i) {
        const InputBinding& b = a.bindings[i];
        BindDevice d;
        if (!DeviceOf(b.control, &d) || d != device || IsStickAxis(b.control) || b.scale == 0) continue;
        if (Sign(b.scale) == want) return static_cast<int>(i);
    }
    return -1;
}

bool SetRowBinding(InputAction& a, float direction, BindDevice device, InputControl control) {
    BindDevice d;
    if (!DeviceOf(control, &d) || d != device || IsStickAxis(control)) return false;
    const InputBinding b{control, Sign(direction)};
    const int at = RowBindingIndex(a, direction, device);
    if (at >= 0) {
        a.bindings[static_cast<size_t>(at)] = b;
    } else {
        a.bindings.push_back(b);
    }
    return true;
}

std::vector<BindingPlace> PlacesUsing(std::span<const InputAction> actions, InputControl button) {
    std::vector<BindingPlace> out;
    if (button == InputControl::None) return out;
    auto add = [&](const InputAction& a, float direction) {
        BindingPlace p{a.name, Sign(direction)};
        if (std::ranges::find(out, p) == out.end()) out.push_back(std::move(p));
    };
    for (const InputAction& a : actions) {
        if (IsUiAction(a.name)) continue;
        for (const InputBinding& b : a.bindings) {
            if (b.scale == 0) continue;
            if (b.control == button) add(a, b.scale);
            for (const StickWays& s : kStickWays) {  // (軸まるごと: - 側に倒すと -scale、+ 側で +scale)
                if (b.control != s.axis) continue;
                if (button == s.minus) add(a, -b.scale);
                if (button == s.plus) add(a, b.scale);
            }
        }
    }
    return out;
}

void ReleaseEverything(InputFrame& f) {
    f.keys = {};
    f.pad = {};
    for (auto& p : f.pads) p = {};
    f.wheel = 0;
}

}  // namespace rm::game_production
