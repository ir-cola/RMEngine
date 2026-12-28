#include "rm_engine/game_production/runtime/Input.h"

#include "core/reflect/Data.h"
#include "platform/Win.h"
#include "platform/Window.h"

#include <Xinput.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <mutex>
#include <utility>

// XInput 1.4 (Windows 8 以降にある)。静的ライブラリがこれを、書き出したゲームのリンクにも運ぶ。
#pragma comment(lib, "xinput.lib")

namespace rm::game_production {

namespace {

constexpr size_t PadIndex(InputControl c) { return static_cast<size_t>(static_cast<int>(c) - kPadControlBase); }
constexpr size_t kLower = PadIndex(InputControl::PadA), kRight = PadIndex(InputControl::PadB);

// パッド `slot` のコントロール `i` の値。UI のアクションでは、右で決定するパッドの下と右を入れ替える。
float PadValue(const InputFrame& f, size_t slot, size_t i, bool ui) {
    if (ui && (i == kLower || i == kRight) && SwapsConfirm(f.confirm, f.padKind[slot])) i = i == kLower ? kRight : kLower;
    return f.pads[slot][i];
}

bool AnySwaps(const InputFrame& f) {
    for (size_t slot = 0; slot < static_cast<size_t>(kPlayers); ++slot) {
        if (f.padConnected[slot] && SwapsConfirm(f.confirm, f.padKind[slot])) return true;
    }
    return false;
}

// コントロールの値: player < 0 (または範囲の外) は全員の、そうでなければそのプレイヤーの。
float Value(const InputFrame& f, InputControl c, int player, int keyboardPlayer, bool ui) {
    const bool everyone = player < 0 || player >= kPlayers;
    const int v = static_cast<int>(c);
    if (v > 0 && v < 256) return (everyone || player == keyboardPlayer) && f.keys[static_cast<size_t>(v)] ? 1.0f : 0.0f;
    if (v < kPadControlBase || v >= kPadControlBase + static_cast<int>(kPadControls)) return 0;
    const size_t i = static_cast<size_t>(v - kPadControlBase);
    if (!everyone) return PadValue(f, static_cast<size_t>(player), i, ui);
    if (!ui || (i != kLower && i != kRight) || !AnySwaps(f)) return f.pad[i];
    float best = 0;  // (入れ替えたものを、一番強く押しているパッドで選び直す)
    for (size_t slot = 0; slot < static_cast<size_t>(kPlayers); ++slot) {
        if (!f.padConnected[slot]) continue;
        const float pv = PadValue(f, slot, i, true);
        if (std::fabs(pv) > std::fabs(best)) best = pv;
    }
    return best;
}

ActionValue Evaluate(const InputAction& a, const InputFrame& f, int player, int keyboardPlayer) {
    const bool ui = IsUiAction(a.name);
    ActionValue out;
    float sum = 0;
    for (const InputBinding& b : a.bindings) {
        const float v = Value(f, b.control, player, keyboardPlayer, ui) * b.scale;
        sum += v;
        if (std::fabs(v) >= 0.5f) out.down = true;
    }
    out.axis = std::clamp(sum, -1.0f, 1.0f);
    return out;
}

}  // namespace

std::vector<InputAction> DefaultInputActions() {
    using C = InputControl;
    auto axis = [](const char* name, std::initializer_list<InputBinding> b) { return InputAction{name, b}; };
    return {
        axis("MoveX", {{C::Left, -1}, {C::Right, 1}, {C::A, -1}, {C::D, 1}, {C::PadLeftStickX, 1}, {C::PadLeft, -1}, {C::PadRight, 1}}),
        axis("MoveY", {{C::Down, -1}, {C::Up, 1}, {C::S, -1}, {C::W, 1}, {C::PadLeftStickY, 1}, {C::PadDown, -1}, {C::PadUp, 1}}),
        axis("Jump", {{C::Space, 1}, {C::PadA, 1}}),
        axis("Fire", {{C::MouseLeft, 1}, {C::Z, 1}, {C::PadX, 1}, {C::PadRT, 1}}),  // (Ctrl は使わない: エディターの Ctrl+P で撃ってしまう)
        // 簡易移動・簡易カメラ (プラグイン 簡易操作) 用。走る、視点 (マウスはスクリプトが別に足す)。2026-12-07 に足した:
        // それより前のゲームの設定には無いので、スクリプトはここの割り当てで読む (ScriptWorld::Action)。
        InputAction{"Run", {{C::Shift, 1}, {C::PadLeftThumb, 1}}, true},  // (切り替えにできる: 押し続けるのがつらい人のため)
        axis("LookX", {{C::PadRightStickX, 1}}),
        axis("LookY", {{C::PadRightStickY, 1}}),
        // ゲーム UI (rm_engine/game_ui) 用: ボタンを選ぶ (矢印、パッドの十字と左スティックの向き)、押す、戻る。
        // どのゲームにもある。その割り当ては、ほかのアクションと同じように変えてよい。決定 (下) と戻る (右) は、
        // 右で決定するパッドでは入れ替えて読む (ゲームの設定の 決定ボタン: EvaluateAction)。
        axis(kUiUp, {{C::Up, 1}, {C::PadUp, 1}, {C::PadLeftStickUp, 1}}),
        axis(kUiDown, {{C::Down, 1}, {C::PadDown, 1}, {C::PadLeftStickDown, 1}}),
        axis(kUiLeft, {{C::Left, 1}, {C::PadLeft, 1}, {C::PadLeftStickLeft, 1}}),
        axis(kUiRight, {{C::Right, 1}, {C::PadRight, 1}, {C::PadLeftStickRight, 1}}),
        axis(kUiSubmit, {{C::Enter, 1}, {C::Space, 1}, {C::PadA, 1}}),
        axis(kUiCancel, {{C::Escape, 1}, {C::PadB, 1}}),
    };
}

void StepToggle(ToggleLatch& t, bool down) {
    t.before = t.on;
    if (down && !t.held) t.on = !t.on;  // (押した瞬間だけ: 押し続けても 1 回)
    t.held = down;
}

std::vector<std::string> SplitNames(std::string_view list) {
    std::vector<std::string> out;
    size_t at = 0;
    while (at <= list.size()) {
        size_t end = list.find(',', at);
        if (end == std::string_view::npos) end = list.size();
        std::string_view name = list.substr(at, end - at);
        while (!name.empty() && (name.front() == ' ' || name.front() == '\t')) name.remove_prefix(1);
        while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) name.remove_suffix(1);
        if (!name.empty() && std::find(out.begin(), out.end(), name) == out.end()) out.emplace_back(name);
        at = end + 1;
    }
    return out;
}

bool IsToggled(const InputAction& a, std::span<const std::string> names) {
    return a.toggleable && std::find(names.begin(), names.end(), a.name) != names.end();
}

const InputAction* ActionOrStandard(std::span<const InputAction> actions, std::string_view name) {
    if (const InputAction* a = FindAction(actions, name)) return a;
    static const std::vector<InputAction> standard = DefaultInputActions();
    return FindAction(standard, name);
}

float ControlValue(const InputFrame& f, InputControl c) {
    const int v = static_cast<int>(c);
    if (v > 0 && v < 256) return f.keys[static_cast<size_t>(v)] ? 1.0f : 0.0f;
    if (v >= kPadControlBase && v < kPadControlBase + static_cast<int>(kPadControls)) return f.pad[static_cast<size_t>(v - kPadControlBase)];
    return 0;
}

ActionValue EvaluateAction(const InputAction& a, const InputFrame& f) { return Evaluate(a, f, -1, 0); }

float ControlValue(const InputFrame& f, InputControl c, int player, int keyboardPlayer) { return Value(f, c, player, keyboardPlayer, false); }

ActionValue EvaluateAction(const InputAction& a, const InputFrame& f, int player, int keyboardPlayer) { return Evaluate(a, f, player, keyboardPlayer); }

InputControl AnyPressed(const InputFrame& now, const InputFrame& before, int player, int keyboardPlayer, float* direction) {
    if (direction) *direction = 1;
    if (player < 0 || player == keyboardPlayer) {
        for (size_t vk = 1; vk < now.keys.size(); ++vk) {
            if (now.keys[vk] && !before.keys[vk]) return static_cast<InputControl>(vk);
        }
    }
    auto look = [&](const std::array<float, kPadControls>& n, const std::array<float, kPadControls>& b) -> InputControl {
        for (size_t i = 0; i < kPadControls; ++i) {
            if (std::fabs(n[i]) >= 0.5f && std::fabs(b[i]) < 0.5f) {
                if (direction) *direction = n[i] < 0 ? -1.0f : 1.0f;
                return static_cast<InputControl>(kPadControlBase + static_cast<int>(i));
            }
        }
        return InputControl::None;
    };
    if (player >= 0 && player < kPlayers) return look(now.pads[static_cast<size_t>(player)], before.pads[static_cast<size_t>(player)]);
    if (player < 0) {
        for (int p = 0; p < kPlayers; ++p) {
            if (const InputControl c = look(now.pads[static_cast<size_t>(p)], before.pads[static_cast<size_t>(p)]); c != InputControl::None) return c;
        }
    }
    return InputControl::None;
}

std::string ControlName(int control) {
    if (const reflect::EnumDesc* d = reflect::FindEnum(typeid(InputControl))) {
        for (const reflect::EnumItem& it : d->items) {
            if (it.value == control && control != 0) return it.name;
        }
    }
    if (control <= 0) return {};
    char buf[16];
    std::snprintf(buf, sizeof(buf), "Key0x%02X", control);
    return buf;
}

// --- パッドの種類ごとの表示と決定ボタン -----------------------------------------------------------

const char* PadKindName(PadKind k) {
    switch (k) {
        case PadKind::Xbox: return "Xbox";
        case PadKind::PlayStation: return "PlayStation";
        case PadKind::Switch: return "Switch";
        case PadKind::Other: return "Controller";
        default: return "";
    }
}

std::string_view ControlLabel(InputControl c, PadKind kind) {
    using C = InputControl;
    struct Row {
        C control;
        const char* xbox;
        const char* ps;
        const char* sw;
    };
    static constexpr Row kRows[] = {
        {C::PadA, "A", "×", "B"},
        {C::PadB, "B", "○", "A"},
        {C::PadX, "X", "□", "Y"},
        {C::PadY, "Y", "△", "X"},
        {C::PadLB, "LB", "L1", "L"},
        {C::PadRB, "RB", "R1", "R"},
        {C::PadBack, "View", "Create", "−"},
        {C::PadStart, "Menu", "Options", "＋"},
        {C::PadLeftThumb, "LS", "L3", "LS"},
        {C::PadRightThumb, "RS", "R3", "RS"},
        {C::PadUp, "↑", "↑", "↑"},
        {C::PadDown, "↓", "↓", "↓"},
        {C::PadLeft, "←", "←", "←"},
        {C::PadRight, "→", "→", "→"},
        {C::PadLT, "LT", "L2", "ZL"},
        {C::PadRT, "RT", "R2", "ZR"},
        {C::PadLeftStickX, "L ←→", "L ←→", "L ←→"},
        {C::PadLeftStickY, "L ↑↓", "L ↑↓", "L ↑↓"},
        {C::PadRightStickX, "R ←→", "R ←→", "R ←→"},
        {C::PadRightStickY, "R ↑↓", "R ↑↓", "R ↑↓"},
        {C::PadLeftStickUp, "L ↑", "L ↑", "L ↑"},
        {C::PadLeftStickDown, "L ↓", "L ↓", "L ↓"},
        {C::PadLeftStickLeft, "L ←", "L ←", "L ←"},
        {C::PadLeftStickRight, "L →", "L →", "L →"},
        {C::PadRightStickUp, "R ↑", "R ↑", "R ↑"},
        {C::PadRightStickDown, "R ↓", "R ↓", "R ↓"},
        {C::PadRightStickLeft, "R ←", "R ←", "R ←"},
        {C::PadRightStickRight, "R →", "R →", "R →"},
    };
    static_assert(std::size(kRows) == kPadControls);
    for (const Row& r : kRows) {
        if (r.control != c) continue;
        switch (kind) {
            case PadKind::PlayStation: return r.ps;
            case PadKind::Switch: return r.sw;
            default: return r.xbox;
        }
    }
    return {};
}

PadKind ShownKind(PadStyle style, PadKind connected) {
    switch (style) {
        case PadStyle::Xbox: return PadKind::Xbox;
        case PadStyle::PlayStation: return PadKind::PlayStation;
        case PadStyle::Switch: return PadKind::Switch;
        default: break;
    }
    return connected == PadKind::PlayStation || connected == PadKind::Switch ? connected : PadKind::Xbox;
}

bool SwapsConfirm(ConfirmButton confirm, PadKind kind) {
    switch (confirm) {
        case ConfirmButton::Lower: return false;
        case ConfirmButton::Right: return kind != PadKind::None;
        default: return kind == PadKind::Switch;
    }
}

bool IsUiAction(std::string_view name) { return name.starts_with("UI"); }

PadKind PlayerPadKind(const InputFrame& f, int player) {
    if (player >= 0 && player < kPlayers) return f.padConnected[static_cast<size_t>(player)] ? f.padKind[static_cast<size_t>(player)] : PadKind::None;
    for (size_t slot = 0; slot < static_cast<size_t>(kPlayers); ++slot) {
        if (f.padConnected[slot]) return f.padKind[slot];
    }
    return PadKind::None;
}

std::string PlayerControlLabel(InputControl c, const InputFrame& f, int player, PadStyle style) {
    const int v = static_cast<int>(c);
    if (v >= kPadControlBase) {
        const std::string_view label = ControlLabel(c, ShownKind(style, PlayerPadKind(f, player)));
        if (!label.empty()) return std::string(label);
    }
    return ControlName(v);
}

std::string ActionLabel(const InputAction& a, const InputFrame& f, int player, PadStyle style) {
    const PadKind kind = PlayerPadKind(f, player);
    auto first = [&](bool pad) -> const InputBinding* {
        for (const InputBinding& b : a.bindings) {
            if (b.control != InputControl::None && (static_cast<int>(b.control) >= kPadControlBase) == pad) return &b;
        }
        return nullptr;
    };
    const bool padFirst = kind != PadKind::None;
    const InputBinding* b = first(padFirst);
    if (!b) b = first(!padFirst);
    if (!b) return {};
    InputControl c = b->control;
    if (IsUiAction(a.name) && SwapsConfirm(f.confirm, kind)) {
        if (c == InputControl::PadA) {
            c = InputControl::PadB;
        } else if (c == InputControl::PadB) {
            c = InputControl::PadA;
        }
    }
    return PlayerControlLabel(c, f, player, style);
}

void FillStickWays(std::array<float, kPadControls>& pad) {
    using C = InputControl;
    auto ways = [&](C x, C y, C up, C down, C left, C right) {
        const float vx = pad[PadIndex(x)], vy = pad[PadIndex(y)];
        pad[PadIndex(up)] = std::max(0.0f, vy);
        pad[PadIndex(down)] = std::max(0.0f, -vy);
        pad[PadIndex(left)] = std::max(0.0f, -vx);
        pad[PadIndex(right)] = std::max(0.0f, vx);
    };
    ways(C::PadLeftStickX, C::PadLeftStickY, C::PadLeftStickUp, C::PadLeftStickDown, C::PadLeftStickLeft, C::PadLeftStickRight);
    ways(C::PadRightStickX, C::PadRightStickY, C::PadRightStickUp, C::PadRightStickDown, C::PadRightStickLeft, C::PadRightStickRight);
}

// --- プレイヤーとパッド ----------------------------------------------------------------------------

bool SetPlayerPad(PlayerPads& padOf, int player, int pad) {
    if (player < 0 || player >= kPlayers || pad < 0 || pad >= kPlayers) return false;
    const auto had = std::find(padOf.begin(), padOf.end(), pad);
    if (had != padOf.end()) *had = padOf[static_cast<size_t>(player)];
    padOf[static_cast<size_t>(player)] = pad;
    return true;
}

namespace {
bool IsMouseButton(size_t vk) { return vk == 0x01 || vk == 0x02 || vk == 0x04 || vk == 0x05 || vk == 0x06; }
}  // namespace

void ReleaseKeyboard(InputFrame& f) {
    for (size_t vk = 0; vk < f.keys.size(); ++vk) {
        if (!IsMouseButton(vk)) f.keys[vk] = 0;
    }
}

bool AnyKeyboardKeyDown(const InputFrame& f) {
    for (size_t vk = 0; vk < f.keys.size(); ++vk) {
        if (!IsMouseButton(vk) && f.keys[vk]) return true;
    }
    return false;
}

void ArrangePlayers(InputFrame& f, const PlayerPads& padOf) {
    if (padOf == kPadsInOrder) return;
    const auto pads = f.pads;
    const auto connected = f.padConnected;
    const auto kinds = f.padKind;
    for (size_t p = 0; p < static_cast<size_t>(kPlayers); ++p) {
        const size_t from = static_cast<size_t>(std::clamp(padOf[p], 0, kPlayers - 1));
        f.pads[p] = pads[from];
        f.padConnected[p] = connected[from];
        f.padKind[p] = kinds[from];
    }
}

// --- 生のパッド --------------------------------------------------------------------------------------

const PadMapping& PadMappingFor(uint16_t vendor, [[maybe_unused]] uint16_t product) {
    // (RawGameController が保つ HID の順の番号。DualShock 4 と DualSense は同じ並び:
    //  ボタン □ × ○ △ L1 R1 L2 R2 Create Options L3 R3 PS タッチパッド、軸 左x 左y 右x L2 R2 右y)
    static const PadMapping kSony{PadKind::PlayStation, {1, 2, 0, 3, 4, 5, 8, 9, 10, 11}, {3, 4}, {-1, -1}, {0, 1, 2, 5}};
    // (Switch の Pro コントローラー: ボタン B A Y X L R ZL ZR − ＋ LS RS HOME キャプチャー (場所で: B が下)、
    //  ZL / ZR はボタン、軸 左x 左y 右x 右y)
    static const PadMapping kNintendo{PadKind::Switch, {0, 1, 2, 3, 4, 5, 8, 9, 10, 11}, {-1, -1}, {6, 7}, {0, 1, 2, 3}};
    // (ほか: よくある並び。合わないパッドは、ボタンの場所がずれることがある)
    static const PadMapping kOther{PadKind::Other, {1, 2, 0, 3, 4, 5, 8, 9, 10, 11}, {-1, -1}, {6, 7}, {0, 1, 2, 3}};
    if (vendor == 0x054C) return kSony;
    if (vendor == 0x057E) return kNintendo;
    return kOther;
}

std::array<float, kPadControls> MapRawPad(const PadMapping& m, std::span<const uint8_t> buttons, int hat, std::span<const double> axes) {
    using C = InputControl;
    std::array<float, kPadControls> v{};
    auto button = [&](int8_t i) { return i >= 0 && static_cast<size_t>(i) < buttons.size() && buttons[static_cast<size_t>(i)] ? 1.0f : 0.0f; };
    auto axis = [&](int8_t i) { return i >= 0 && static_cast<size_t>(i) < axes.size() && std::isfinite(axes[static_cast<size_t>(i)]) ? axes[static_cast<size_t>(i)] : 0.5; };
    static constexpr C kButtons[] = {C::PadA, C::PadB, C::PadX, C::PadY, C::PadLB, C::PadRB, C::PadBack, C::PadStart, C::PadLeftThumb, C::PadRightThumb};
    for (size_t i = 0; i < std::size(kButtons); ++i) v[PadIndex(kButtons[i])] = button(m.buttons[i]);
    // 十字キー: スイッチ (0 真ん中、1 上、そこから右回りに 45 度ずつ)。
    if (hat >= 1 && hat <= 8) {
        v[PadIndex(C::PadUp)] = hat == 8 || hat == 1 || hat == 2 ? 1.0f : 0.0f;
        v[PadIndex(C::PadRight)] = hat >= 2 && hat <= 4 ? 1.0f : 0.0f;
        v[PadIndex(C::PadDown)] = hat >= 4 && hat <= 6 ? 1.0f : 0.0f;
        v[PadIndex(C::PadLeft)] = hat >= 6 && hat <= 8 ? 1.0f : 0.0f;
    }
    // トリガー: 軸 (0..1。XInput と同じしきい値) か、ボタン。
    const C triggers[2] = {C::PadLT, C::PadRT};
    for (size_t t = 0; t < 2; ++t) {
        if (m.triggerAxes[t] >= 0 && static_cast<size_t>(m.triggerAxes[t]) < axes.size()) {
            v[PadIndex(triggers[t])] = TriggerValue(static_cast<int>(std::lround(std::clamp(axis(m.triggerAxes[t]), 0.0, 1.0) * 255.0)), XINPUT_GAMEPAD_TRIGGER_THRESHOLD);
        } else {
            v[PadIndex(triggers[t])] = button(m.triggerButtons[t]);
        }
    }
    // スティック: 0..1 (真ん中 0.5、下が 1) -> -1..1 (上が +)、XInput と同じ丸いデッドゾーン。
    auto stick = [&](int8_t xi, int8_t yi, int deadZone) {
        const int x = static_cast<int>(std::lround((std::clamp(axis(xi), 0.0, 1.0) * 2.0 - 1.0) * 32767.0));
        const int y = static_cast<int>(std::lround(-(std::clamp(axis(yi), 0.0, 1.0) * 2.0 - 1.0) * 32767.0));
        return StickValue(x, y, deadZone);
    };
    const auto left = stick(m.stickAxes[0], m.stickAxes[1], XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    const auto right = stick(m.stickAxes[2], m.stickAxes[3], XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
    v[PadIndex(C::PadLeftStickX)] = left[0];
    v[PadIndex(C::PadLeftStickY)] = left[1];
    v[PadIndex(C::PadRightStickX)] = right[0];
    v[PadIndex(C::PadRightStickY)] = right[1];
    FillStickWays(v);
    return v;
}

std::array<std::string, kPlayers> AssignSlots(const std::array<std::string, kPlayers>& before, std::span<const PadSeat> present) {
    std::array<std::string, kPlayers> out;
    auto there = [&](const std::string& id) { return std::any_of(present.begin(), present.end(), [&](const PadSeat& s) { return s.id == id; }); };
    auto seated = [&](const std::string& id) { return std::find(out.begin(), out.end(), id) != out.end(); };
    // まだあるものは、その番号のまま ...
    for (size_t i = 0; i < out.size(); ++i) {
        if (!before[i].empty() && there(before[i])) out[i] = before[i];
    }
    // ... 新しいものは、入りたい番号が空いていればそこ ...
    for (const PadSeat& s : present) {
        if (s.id.empty() || seated(s.id) || s.preferred < 0 || s.preferred >= kPlayers) continue;
        if (out[static_cast<size_t>(s.preferred)].empty()) out[static_cast<size_t>(s.preferred)] = s.id;
    }
    // ... でなければ最初の空き (5 つ目からは、空くまで待つ)。
    for (const PadSeat& s : present) {
        if (s.id.empty() || seated(s.id)) continue;
        for (std::string& slot : out) {
            if (slot.empty()) {
                slot = s.id;
                break;
            }
        }
    }
    return out;
}

json::Value BindingsToJson(std::span<const InputAction> actions) {
    json::Value doc = json::Value::MakeObject();
    doc.Set("kind", json::Value(std::string(kBindingsKind)));
    doc.Set("format", json::Value(int64_t{1}));
    json::Value list = json::Value::MakeArray();
    for (const InputAction& a : actions) list.Push(reflect::Save(a));
    doc.Set("actions", std::move(list));
    return doc;
}

std::vector<InputAction> BindingsFromJson(std::span<const InputAction> game, const json::Value& saved) {
    std::vector<InputAction> out(game.begin(), game.end());
    if (saved.Get("kind").AsString() != kBindingsKind) return out;
    for (const json::Value& item : saved.Get("actions").Items()) {
        InputAction read;
        reflect::Load(read, item);
        for (InputAction& a : out) {
            if (a.name == read.name) a.bindings = std::move(read.bindings);
        }
    }
    return out;
}

const InputAction* FindAction(std::span<const InputAction> actions, std::string_view name) {
    for (const InputAction& a : actions) {
        if (a.name == name) return &a;
    }
    return nullptr;
}

void DropMouseButtons(InputFrame& f) {
    for (const InputControl b : {InputControl::MouseLeft, InputControl::MouseRight, InputControl::MouseMiddle, InputControl::MouseX1, InputControl::MouseX2}) {
        f.keys[static_cast<size_t>(b)] = 0;
    }
}

std::array<float, 2> StickValue(int x, int y, int deadZone) {
    const float fx = static_cast<float>(std::clamp(x, -32767, 32767));
    const float fy = static_cast<float>(std::clamp(y, -32767, 32767));
    const float length = std::sqrt(fx * fx + fy * fy);
    const float dz = static_cast<float>(std::clamp(deadZone, 0, 32766));
    if (length <= dz) return {0, 0};
    const float scaled = std::min(1.0f, (length - dz) / (32767.0f - dz));
    return {std::clamp(fx / length * scaled, -1.0f, 1.0f), std::clamp(fy / length * scaled, -1.0f, 1.0f)};
}

float TriggerValue(int v, int threshold) {
    const int t = std::clamp(threshold, 0, 254);
    if (v <= t) return 0;
    return std::min(1.0f, static_cast<float>(v - t) / static_cast<float>(255 - t));
}

void AddMissedPresses(InputFrame& f, const KeyPresses& now, const KeyPresses& seen) {
    for (size_t vk = 1; vk < f.keys.size(); ++vk) {
        if (now.count[vk] != seen.count[vk]) f.keys[vk] = 1;
    }
}

void HideAltEnter(AltEnter& state, InputFrame& f, bool message) {
    if (!f.keys[VK_RETURN]) {
        state = {};
        return;
    }
    if (message || (!state.down && f.keys[VK_MENU])) state.hidden = true;
    state.down = true;
    if (state.hidden) f.keys[VK_RETURN] = 0;
}

namespace {

// 自分が作られたスレッドのキー押下メッセージを数える (スレッドごとに 1 つ: 最初の Read が作る)。
class PressHook {
public:
    PressHook() : hook_(SetWindowsHookExW(WH_GETMESSAGE, &PressHook::Proc, nullptr, GetCurrentThreadId())) {}
    ~PressHook() {
        if (hook_) UnhookWindowsHookEx(hook_);
    }
    PressHook(const PressHook&) = delete;
    PressHook& operator=(const PressHook&) = delete;

    static PressHook& OfThisThread() {
        thread_local PressHook hook;
        return hook;
    }
    const KeyPresses& Presses() const { return presses_; }
    // 前に呼んでからのホイールのノッチ数。
    float TakeWheel() { return std::exchange(wheel_, 0.0f); }
    // 前に呼んでから Alt+Enter が押されたか。
    bool TakeAltEnter() { return std::exchange(altEnter_, false); }

private:
    static LRESULT CALLBACK Proc(int code, WPARAM wp, LPARAM lp) {
        if (code == HC_ACTION && wp == PM_REMOVE) OfThisThread().Count(*reinterpret_cast<const MSG*>(lp));
        return CallNextHookEx(nullptr, code, wp, lp);
    }
    void Count(const MSG& m) {
        auto add = [&](WPARAM vk) {
            if (vk > 0 && vk < presses_.count.size()) ++presses_.count[vk];
        };
        switch (m.message) {
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (!(m.lParam & (LPARAM{1} << 30))) add(m.wParam);  // (押しっぱなしのリピートは数えない)
            if (platform::IsAltEnter(m.message, m.wParam, m.lParam)) altEnter_ = true;
            break;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK: add(VK_LBUTTON); break;
        case WM_RBUTTONDOWN:
        case WM_RBUTTONDBLCLK: add(VK_RBUTTON); break;
        case WM_MBUTTONDOWN:
        case WM_MBUTTONDBLCLK: add(VK_MBUTTON); break;
        case WM_MOUSEWHEEL: wheel_ += static_cast<float>(GET_WHEEL_DELTA_WPARAM(m.wParam)) / WHEEL_DELTA; break;
        case WM_XBUTTONDOWN:
        case WM_XBUTTONDBLCLK: add(GET_XBUTTON_WPARAM(m.wParam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2); break;
        default: break;
        }
    }

    HHOOK hook_ = nullptr;
    KeyPresses presses_;
    float wheel_ = 0;
    bool altEnter_ = false;
};

// このプロセスのウィンドウが前にある (他のアプリのキーはゲームのものではない)。
bool InFront() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

// Xbox のパッドの値を InputControl の順で (PadA ..)。
std::array<float, kPadControls> PadValues(const XINPUT_GAMEPAD& g) {
    static constexpr WORD kButtons[] = {XINPUT_GAMEPAD_A,          XINPUT_GAMEPAD_B,           XINPUT_GAMEPAD_X,         XINPUT_GAMEPAD_Y,
                                        XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, XINPUT_GAMEPAD_BACK,   XINPUT_GAMEPAD_START,
                                        XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB,  XINPUT_GAMEPAD_DPAD_UP,   XINPUT_GAMEPAD_DPAD_DOWN,
                                        XINPUT_GAMEPAD_DPAD_LEFT,  XINPUT_GAMEPAD_DPAD_RIGHT};
    std::array<float, kPadControls> v{};
    size_t i = 0;
    for (const WORD b : kButtons) v[i++] = (g.wButtons & b) ? 1.0f : 0.0f;
    v[i++] = TriggerValue(g.bLeftTrigger, XINPUT_GAMEPAD_TRIGGER_THRESHOLD);
    v[i++] = TriggerValue(g.bRightTrigger, XINPUT_GAMEPAD_TRIGGER_THRESHOLD);
    const auto left = StickValue(g.sThumbLX, g.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    const auto right = StickValue(g.sThumbRX, g.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
    v[i++] = left[0];
    v[i++] = left[1];
    v[i++] = right[0];
    v[i++] = right[1];
    FillStickWays(v);
    return v;
}

// プロセスに 1 つの、パッドの番号の表 (InputReader とデバッグパネルの PadWatcher が同じ番号を見る)。
// XInput の空の番号は 1 秒後にしか聞き直さない。電池は 5 秒ごと (ゆっくり変わる)。
class PadHub {
public:
    static PadHub& Get() {
        static PadHub hub;
        return hub;
    }

    std::array<PadState, kPlayers> Read(bool battery) {
        std::lock_guard<std::mutex> g(lock_);
        const uint64_t now = GetTickCount64();
        struct Found {
            PadSeat seat;
            PadState state;
            int xinput = -1;
        };
        std::vector<Found> found;
        for (DWORD x = 0; x < 4; ++x) {
            if (now < nextLook_[x]) continue;
            XINPUT_STATE s{};
            if (XInputGetState(x, &s) != ERROR_SUCCESS) {
                nextLook_[x] = now + 1000;
                xinputBattery_[x] = -1;
                xinputBatteryAt_[x] = 0;
                continue;
            }
            nextLook_[x] = 0;
            Found f;
            f.seat = {"xinput:" + std::to_string(x), static_cast<int>(x)};
            f.xinput = static_cast<int>(x);
            f.state.connected = true;
            f.state.kind = PadKind::Xbox;
            f.state.name = "Xbox Controller";
            f.state.values = PadValues(s.Gamepad);
            if (battery && now >= xinputBatteryAt_[x]) {
                xinputBatteryAt_[x] = now + 5000;
                XINPUT_BATTERY_INFORMATION b{};
                xinputBattery_[x] = XInputGetBatteryInformation(x, BATTERY_DEVTYPE_GAMEPAD, &b) == ERROR_SUCCESS &&
                                            (b.BatteryType == BATTERY_TYPE_ALKALINE || b.BatteryType == BATTERY_TYPE_NIMH)
                                        ? static_cast<int>(b.BatteryLevel)
                                        : -1;
            }
            f.state.battery = xinputBattery_[x];
            found.push_back(std::move(f));
        }
        const bool rawBattery = battery && now >= rawBatteryAt_;
        if (rawBattery) rawBatteryAt_ = now + 5000;
        std::vector<RawPad> raw;
        rawUnavailable_ = !ReadRawPads(raw, rawBattery);
        for (const RawPad& r : raw) {
            const PadMapping& m = PadMappingFor(r.vendor, r.product);
            Found f;
            f.seat = {"wgi:" + r.id, -1};
            f.state.connected = true;
            f.state.kind = m.kind;
            f.state.name = r.name.empty() ? std::string(PadKindName(m.kind)) : r.name;
            f.state.values = MapRawPad(m, r.buttons, r.hat, r.axes);
            if (rawBattery) rawBattery_[f.seat.id] = r.battery;
            if (const auto it = rawBattery_.find(f.seat.id); it != rawBattery_.end()) f.state.battery = it->second;
            found.push_back(std::move(f));
        }
        std::vector<PadSeat> seats;
        for (const Found& f : found) seats.push_back(f.seat);
        slots_ = AssignSlots(slots_, seats);
        std::array<PadState, kPlayers> out;
        for (size_t i = 0; i < slots_.size(); ++i) {
            xinputOf_[i] = -1;
            for (Found& f : found) {
                if (slots_[i].empty() || f.seat.id != slots_[i]) continue;
                out[i] = std::move(f.state);
                xinputOf_[i] = f.xinput;
            }
        }
        return out;
    }

    // パッドの番号の XInput の番号 (-1: Xbox のパッドでない、または無い)。
    int XInputOf(int slot) {
        std::lock_guard<std::mutex> g(lock_);
        return slot >= 0 && slot < kPlayers ? xinputOf_[static_cast<size_t>(slot)] : -1;
    }
    bool RawUnavailable() {
        std::lock_guard<std::mutex> g(lock_);
        return rawUnavailable_;
    }

private:
    std::mutex lock_;
    std::array<uint64_t, 4> nextLook_{};  // XInput の番号ごと: 空の番号をもう一度聞く時刻
    std::array<uint64_t, 4> xinputBatteryAt_{};
    std::array<int, 4> xinputBattery_{-1, -1, -1, -1};
    uint64_t rawBatteryAt_ = 0;
    std::unordered_map<std::string, int> rawBattery_;
    std::array<std::string, kPlayers> slots_;  // パッドの番号ごとの id ("" 空き)
    std::array<int, kPlayers> xinputOf_{-1, -1, -1, -1};
    bool rawUnavailable_ = false;
};

}  // namespace

std::array<PadState, kPlayers> PadWatcher::Read() { return PadHub::Get().Read(true); }

bool PadWatcher::RawPadsUnavailable() { return PadHub::Get().RawUnavailable(); }

void InputReader::Forget() {
    seen_ = PressHook::OfThisThread().Presses();
    PressHook::OfThisThread().TakeWheel();
}

InputReader::~InputReader() { StopVibration(); }

void InputReader::Vibrate(int slot, float low, float high, double seconds) {
    const int x = PadHub::Get().XInputOf(slot);
    if (x < 0) return;  // (Xbox のパッドだけ)
    // (NaN: 止める - NaN は WORD になる途中で何かの数になってしまう。最長でも 1 日)
    if (!std::isfinite(low)) low = 0;
    if (!std::isfinite(high)) high = 0;
    seconds = std::isfinite(seconds) ? std::min(seconds, 86400.0) : 0.0;
    XINPUT_VIBRATION v{};
    v.wLeftMotorSpeed = static_cast<WORD>(std::clamp(low, 0.0f, 1.0f) * 65535.0f);
    v.wRightMotorSpeed = static_cast<WORD>(std::clamp(high, 0.0f, 1.0f) * 65535.0f);
    if (XInputSetState(static_cast<DWORD>(x), &v) != ERROR_SUCCESS) return;
    const bool still = v.wLeftMotorSpeed == 0 && v.wRightMotorSpeed == 0;
    shakeUntil_[static_cast<size_t>(x)] = still ? 0 : GetTickCount64() + static_cast<uint64_t>(std::max(0.0, seconds) * 1000.0);
}

void InputReader::StopVibration() {
    for (DWORD x = 0; x < 4; ++x) {
        if (shakeUntil_[x] == 0) continue;
        XINPUT_VIBRATION v{};
        XInputSetState(x, &v);
        shakeUntil_[x] = 0;
    }
}

InputFrame InputReader::Read() {
    InputFrame f;
    const KeyPresses& presses = PressHook::OfThisThread().Presses();
    const KeyPresses seen = std::exchange(seen_, presses);
    const float wheel = PressHook::OfThisThread().TakeWheel();
    const bool altEnter = PressHook::OfThisThread().TakeAltEnter();
    const uint64_t now = GetTickCount64();
    for (DWORD x = 0; x < 4; ++x) {
        if (shakeUntil_[x] != 0 && now >= shakeUntil_[x]) {
            XINPUT_VIBRATION v{};
            XInputSetState(x, &v);
            shakeUntil_[x] = 0;
        }
    }
    if (!InFront()) {
        StopVibration();  // (プレイヤーが別のアプリに移った)
        return f;
    }
    f.wheel = wheel;
    for (int vk = 1; vk < 256; ++vk) f.keys[static_cast<size_t>(vk)] = !KeyStateUnreadable(vk) && (GetAsyncKeyState(vk) & 0x8000) ? 1 : 0;
    // GetAsyncKeyState はマウスの物理ボタンを読む: 入れ替えている (左利き) ときは論理ボタンに直す
    // (メッセージのほうは、すでに論理ボタン)。
    if (GetSystemMetrics(SM_SWAPBUTTON)) std::swap(f.keys[VK_LBUTTON], f.keys[VK_RBUTTON]);
    AddMissedPresses(f, presses, seen);
    HideAltEnter(altEnter_, f, altEnter);
    const std::array<PadState, kPlayers> pads = PadHub::Get().Read(false);
    for (size_t slot = 0; slot < pads.size(); ++slot) {
        if (!pads[slot].connected) continue;
        const auto& v = pads[slot].values;
        f.pads[slot] = v;
        f.padConnected[slot] = 1;
        f.padKind[slot] = pads[slot].kind;
        for (size_t i = 0; i < kPadControls; ++i) {
            if (std::fabs(v[i]) > std::fabs(f.pad[i])) f.pad[i] = v[i];
        }
    }
    return f;
}

}  // namespace rm::game_production
