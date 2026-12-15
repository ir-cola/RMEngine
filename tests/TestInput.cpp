// アクション名による入力のテスト (ゲーム制作の runtime/Input と、スクリプトの部品
// "rm_engine.game_production.input")。1 フレームでのアクションの状態 (押している、複数の割り当ての
// 軸の足し算)、デッドゾーン、2 フレームにわたる Pressed / Released、一覧に無い名前、既定の一覧、
// 名前で保存される設定の 入力 (このバージョンが知らない入力は残す)。パッドの種類ごとのボタンの名前、
// 決定ボタンの入れ替え (UI のアクションだけ)、生のパッド (PlayStation / Switch) の読み方、パッドの番号の
// 決め方、プレイヤーとパッドの付け替え。

#include "Test.h"

#include "core/reflect/Data.h"
#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <algorithm>
#include <cmath>

using namespace rm;
using namespace rm::game_production;

namespace {

bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

InputFrame Keys(std::initializer_list<int> held) {
    InputFrame f;
    for (int vk : held) f.keys[static_cast<size_t>(vk)] = 1;
    return f;
}

void Pad(InputFrame& f, InputControl c, float v) { f.pad[static_cast<size_t>(static_cast<int>(c) - kPadControlBase)] = v; }

}  // namespace

RM_TEST(Input_ControlValues) {
    InputFrame f = Keys({0x20, 0x01});
    Pad(f, InputControl::PadLeftStickX, -0.75f);
    CHECK(ControlValue(f, InputControl::Space) == 1 && ControlValue(f, InputControl::MouseLeft) == 1);
    CHECK(ControlValue(f, InputControl::Enter) == 0 && ControlValue(f, InputControl::None) == 0);
    CHECK(Near(ControlValue(f, InputControl::PadLeftStickX), -0.75f));
    CHECK(ControlValue(f, static_cast<InputControl>(0x500)) == 0);  // (このバージョンが読まない値)
}

RM_TEST(Input_AxisAddsTheBindings_DownAtHalf) {
    const std::vector<InputAction> list = DefaultInputActions();
    const InputAction* moveX = FindAction(list, "MoveX");
    CHECK(moveX != nullptr && FindAction(list, "movex") == nullptr && FindAction(list, "Nothing") == nullptr);
    if (!moveX) return;
    CHECK(EvaluateAction(*moveX, {}).axis == 0 && !EvaluateAction(*moveX, {}).down);
    CHECK(EvaluateAction(*moveX, Keys({0x25})).axis == -1 && EvaluateAction(*moveX, Keys({0x25})).down);  // ←
    CHECK(EvaluateAction(*moveX, Keys({0x27})).axis == 1);                                                // →
    CHECK(EvaluateAction(*moveX, Keys({0x25, 0x27})).axis == 0);  // 両方: 打ち消し合う
    CHECK(EvaluateAction(*moveX, Keys({0x27, 'D'})).axis == 1);   // → と D: 1 に切る
    // スティック: 倒した分だけ。半分から押している扱い (左も同じ)。
    InputFrame f;
    Pad(f, InputControl::PadLeftStickX, 0.3f);
    CHECK(Near(EvaluateAction(*moveX, f).axis, 0.3f) && !EvaluateAction(*moveX, f).down);
    Pad(f, InputControl::PadLeftStickX, -0.6f);
    CHECK(Near(EvaluateAction(*moveX, f).axis, -0.6f) && EvaluateAction(*moveX, f).down);
    // 割り当ての 向き が値を掛ける。
    const InputAction slow{"Slow", {{InputControl::Space, 0.25f}}};
    CHECK(Near(EvaluateAction(slow, Keys({0x20})).axis, 0.25f) && !EvaluateAction(slow, Keys({0x20})).down);
}

RM_TEST(Input_DefaultList) {
    const std::vector<InputAction> list = DefaultInputActions();
    for (const char* name : {"MoveX", "MoveY", "Jump", "Fire"}) CHECK(FindAction(list, name) != nullptr);
    const InputAction* jump = FindAction(list, "Jump");
    InputFrame pad;
    Pad(pad, InputControl::PadA, 1);
    CHECK(jump && EvaluateAction(*jump, Keys({0x20})).down && EvaluateAction(*jump, pad).down);
    const InputAction* moveY = FindAction(list, "MoveY");
    CHECK(moveY && EvaluateAction(*moveY, Keys({'W'})).axis == 1 && EvaluateAction(*moveY, Keys({0x28})).axis == -1);  // up = +
    // 新しいゲームの設定には、これがある。
    const GameSettings s;
    CHECK(s.input.size() == list.size());
}

RM_TEST(Input_StickDeadZoneAndTrigger) {
    CHECK(StickValue(7000, 0, 7849)[0] == 0);  // デッドゾーンの内側
    const auto full = StickValue(32767, 0, 7849);
    CHECK(Near(full[0], 1) && full[1] == 0);
    const auto half = StickValue(0, -(7849 + (32767 - 7849) / 2), 7849);
    CHECK(Near(half[1], -0.5f) && half[0] == 0);
    const auto diag = StickValue(30000, 30000, 7849);  // 丸く: 向きは保ち、長さは 1 に切る
    CHECK(Near(diag[0], diag[1]) && std::sqrt(diag[0] * diag[0] + diag[1] * diag[1]) <= 1.0001f);
    CHECK(StickValue(-32768, 0, 7849)[0] == -1);
    CHECK(TriggerValue(30, 30) == 0 && TriggerValue(255, 30) == 1 && TriggerValue(0, 30) == 0);
}

RM_TEST(Input_ThroughTheScriptsPart_PressedAndReleased) {
    ScriptWorld w;
    const std::vector<InputAction> list = DefaultInputActions();
    w.actions = &list;
    std::string told;
    w.log = [&](int, std::string_view t) { told += std::string(t) + "\n"; };
    bool space = false;
    w.readInput = [&] { return space ? Keys({0x20}) : InputFrame{}; };
    const RmApi api = MakeScriptApi(w);
    const auto* in = static_cast<const RmInputApi*>(api.part(api.ctx, RM_PART_INPUT, RM_PART_INPUT_VERSION));
    CHECK(in != nullptr && api.part(api.ctx, RM_PART_INPUT, RM_PART_INPUT_VERSION2) != nullptr);
    CHECK(api.part(api.ctx, RM_PART_INPUT, RM_PART_INPUT_VERSION3) != nullptr && api.part(api.ctx, RM_PART_INPUT, RM_PART_INPUT_VERSION4) != nullptr);
    CHECK(api.part(api.ctx, RM_PART_INPUT, RM_PART_INPUT_VERSION4 + 1) == nullptr);
    if (!in) return;
    w.ReadInput();
    CHECK(in->down(api.ctx, "Jump") == 0 && in->pressed(api.ctx, "Jump") == 0);
    space = true;
    w.ReadInput();
    CHECK(in->down(api.ctx, "Jump") == 1 && in->pressed(api.ctx, "Jump") == 1 && in->released(api.ctx, "Jump") == 0);
    w.ReadInput();
    CHECK(in->down(api.ctx, "Jump") == 1 && in->pressed(api.ctx, "Jump") == 0);  // 1 回の押下で 1 回
    space = false;
    w.ReadInput();
    CHECK(in->down(api.ctx, "Jump") == 0 && in->released(api.ctx, "Jump") == 1);
    // 一覧に無い名前: 何もせず、1 回だけ知らせる。
    CHECK(in->down(api.ctx, "Jmup") == 0 && in->axis(api.ctx, "Jmup") == 0);
    CHECK(told.find("「Jmup」") != std::string::npos && told.find("「Jmup」") == told.rfind("「Jmup」"));
    CHECK(in->down(api.ctx, nullptr) == 0);
    // 一覧がまったく無い (一覧を渡さないホスト): 何も押されていない。
    w.actions = nullptr;
    space = true;
    w.ReadInput();
    CHECK(in->down(api.ctx, "Jump") == 0);
}

RM_TEST(Input_SavedByName_AnUnknownInputKept) {
    GameSettings s;
    s.input = {{"Shoot", {{InputControl::PadRT, 1}, {InputControl::Z, -1}}}};
    json::Value saved = reflect::Save(s);
    const json::Value& b = saved.Get("input").Items()[0].Get("bindings");
    CHECK(b.Items()[0].Get("control").AsString() == "PadRT" && b.Items()[1].Get("control").AsString() == "Z");
    // 新しいバージョンの入力 ("PadPaddle1"): 知らないものとして表示し、そのまま書き戻す。
    json::Value edited = saved;
    json::Value action = saved.Get("input").Items()[0];
    json::Value bindings = json::Value::MakeArray();
    json::Value one = action.Get("bindings").Items()[0];
    one.Set("control", json::Value("PadPaddle1"));
    bindings.Push(one);
    action.Set("bindings", bindings);
    json::Value list = json::Value::MakeArray();
    list.Push(action);
    edited.Set("input", list);
    GameSettings back;
    reflect::Unknowns u;
    reflect::Warnings warnings;
    reflect::Load(back, edited, &u, &warnings);
    CHECK(back.input.size() == 1 && back.input[0].name == "Shoot" && back.input[0].bindings.size() == 1);
    const json::Value again = reflect::Save(back, &u);
    CHECK(again.Get("input").Items()[0].Get("bindings").Items()[0].Get("control").AsString() == "PadPaddle1");
}

RM_TEST(Input_MouseButtonsDropped_DefaultFireHasNoCtrl) {
    // エディターの Play: ゲームビューの外のクリックはゲームのものではない (キーはそのまま)。
    InputFrame f = Keys({0x01, 0x02, 0x20});
    DropMouseButtons(f);
    CHECK(ControlValue(f, InputControl::MouseLeft) == 0 && ControlValue(f, InputControl::MouseRight) == 0 && ControlValue(f, InputControl::Space) == 1);
    // Ctrl はエディターのもの (Ctrl+P): 既定の Fire には入れない。
    const std::vector<InputAction> list = DefaultInputActions();
    const InputAction* fire = FindAction(list, "Fire");
    CHECK(fire && std::none_of(fire->bindings.begin(), fire->bindings.end(), [](const InputBinding& b) { return b.control == InputControl::Ctrl; }));
    CHECK(fire && EvaluateAction(*fire, Keys({'Z'})).down);
}

RM_TEST(Input_KeyTappedBetweenFrames_IsDownForOneFrame) {
    // フレームが見る前に Backspace を押して離した: 今は押していないが、回数は増えた。
    KeyPresses seen;
    KeyPresses now = seen;
    ++now.count[0x08];
    InputFrame f = Keys({0x20});  // Space を押している
    AddMissedPresses(f, now, seen);
    CHECK(ControlValue(f, InputControl::Backspace) == 1 && ControlValue(f, InputControl::Space) == 1);
    CHECK(ControlValue(f, InputControl::Escape) == 0);
    // 次のフレーム: 新しく押したものは無い -> また上がった (Released が見る)。
    InputFrame next;
    AddMissedPresses(next, now, now);
    CHECK(ControlValue(next, InputControl::Backspace) == 0);
}

namespace {

size_t At(InputControl c) { return static_cast<size_t>(static_cast<int>(c) - kPadControlBase); }

// パッド `slot` に種類 `kind` のパッドをつなぎ、コントロール `c` を `v` にする (全員分の pad も)。
void Plug(InputFrame& f, size_t slot, PadKind kind, InputControl c = InputControl::None, float v = 0) {
    f.padConnected[slot] = 1;
    f.padKind[slot] = kind;
    if (c == InputControl::None) return;
    f.pads[slot][At(c)] = v;
    if (std::fabs(v) > std::fabs(f.pad[At(c)])) f.pad[At(c)] = v;
}

}  // namespace

RM_TEST(Input_PadLabels_ByKind) {
    CHECK(ControlLabel(InputControl::PadA, PadKind::Xbox) == "A" && ControlLabel(InputControl::PadA, PadKind::PlayStation) == "×" &&
          ControlLabel(InputControl::PadA, PadKind::Switch) == "B");
    CHECK(ControlLabel(InputControl::PadB, PadKind::PlayStation) == "○" && ControlLabel(InputControl::PadB, PadKind::Switch) == "A");
    CHECK(ControlLabel(InputControl::PadX, PadKind::PlayStation) == "□" && ControlLabel(InputControl::PadY, PadKind::PlayStation) == "△");
    CHECK(ControlLabel(InputControl::PadY, PadKind::Switch) == "X" && ControlLabel(InputControl::PadRT, PadKind::Switch) == "ZR");
    CHECK(ControlLabel(InputControl::PadLB, PadKind::PlayStation) == "L1" && ControlLabel(InputControl::PadStart, PadKind::Switch) == "＋");
    // つないでいない・ほかのパッド: Xbox の名前。キー: 無い (ControlName のもの)。
    CHECK(ControlLabel(InputControl::PadA, PadKind::None) == "A" && ControlLabel(InputControl::PadA, PadKind::Other) == "A");
    CHECK(ControlLabel(InputControl::Space, PadKind::Xbox).empty());
    CHECK(ControlLabel(InputControl::PadRightStickRight, PadKind::Xbox) == "R →");
    // 見せる種類: 設定が決めていればそれ、自動ならパッドの種類 (ほか / なし: Xbox)。
    CHECK(ShownKind(PadStyle::Auto, PadKind::PlayStation) == PadKind::PlayStation && ShownKind(PadStyle::Auto, PadKind::None) == PadKind::Xbox);
    CHECK(ShownKind(PadStyle::Auto, PadKind::Other) == PadKind::Xbox && ShownKind(PadStyle::Switch, PadKind::PlayStation) == PadKind::Switch);
    // プレイヤーに見せる名前 (キーは ControlName)。
    InputFrame f;
    Plug(f, 1, PadKind::PlayStation);
    CHECK(PlayerControlLabel(InputControl::PadA, f, 1, PadStyle::Auto) == "×" && PlayerControlLabel(InputControl::PadA, f, 0, PadStyle::Auto) == "A");
    CHECK(PlayerControlLabel(InputControl::PadA, f, -1, PadStyle::Auto) == "×" && PlayerControlLabel(InputControl::Enter, f, 1, PadStyle::Auto) == "Enter");
    CHECK(PlayerControlLabel(InputControl::PadA, f, 1, PadStyle::Xbox) == "A");
}

RM_TEST(Input_ConfirmButton_SwapsOnlyTheUiActions) {
    CHECK(SwapsConfirm(ConfirmButton::Auto, PadKind::Switch) && !SwapsConfirm(ConfirmButton::Auto, PadKind::PlayStation));
    CHECK(!SwapsConfirm(ConfirmButton::Lower, PadKind::Switch) && SwapsConfirm(ConfirmButton::Right, PadKind::Xbox));
    CHECK(!SwapsConfirm(ConfirmButton::Right, PadKind::None) && IsUiAction("UISubmit") && !IsUiAction("Jump"));
    const std::vector<InputAction> list = DefaultInputActions();
    const InputAction* submit = FindAction(list, kUiSubmit);
    const InputAction* cancel = FindAction(list, kUiCancel);
    const InputAction* jump = FindAction(list, "Jump");
    CHECK(submit && cancel && jump);
    if (!submit || !cancel || !jump) return;
    // Switch のパッドの右のボタン (A) を押した: 自動では UI の決定、ジャンプではない。
    InputFrame sw;
    Plug(sw, 0, PadKind::Switch, InputControl::PadB, 1);
    CHECK(EvaluateAction(*submit, sw).down && !EvaluateAction(*cancel, sw).down && !EvaluateAction(*jump, sw).down);
    CHECK(EvaluateAction(*submit, sw, 0, 0).down && !EvaluateAction(*submit, sw, 1, 0).down);
    // 下のボタン (B): 戻る。ジャンプはそのまま下のボタン。
    InputFrame swLower;
    Plug(swLower, 0, PadKind::Switch, InputControl::PadA, 1);
    CHECK(!EvaluateAction(*submit, swLower).down && EvaluateAction(*cancel, swLower).down && EvaluateAction(*jump, swLower).down);
    // 「いつも下」: 入れ替えない。
    sw.confirm = ConfirmButton::Lower;
    CHECK(!EvaluateAction(*submit, sw).down && EvaluateAction(*cancel, sw).down);
    // PlayStation のパッドは自動では入れ替えず、「いつも右」なら入れ替える。
    InputFrame ps;
    Plug(ps, 1, PadKind::PlayStation, InputControl::PadA, 1);
    CHECK(EvaluateAction(*submit, ps).down);
    ps.confirm = ConfirmButton::Right;
    CHECK(!EvaluateAction(*submit, ps).down && EvaluateAction(*cancel, ps).down && EvaluateAction(*cancel, ps, 1, 0).down);
    // 2 つのパッド: Switch の右 (決定) と Xbox の何も押していないもの -> 全員で読んでも決定。
    InputFrame two;
    Plug(two, 0, PadKind::Xbox);
    Plug(two, 1, PadKind::Switch, InputControl::PadB, 1);
    CHECK(EvaluateAction(*submit, two).down && !EvaluateAction(*cancel, two).down);
    // キーボードは変わらない。
    InputFrame keys = Keys({0x0D});
    keys.confirm = ConfirmButton::Right;
    CHECK(EvaluateAction(*submit, keys).down);
    // 案内の名前: Switch では決定が「A」、PlayStation では「×」、パッドが無ければキー。
    InputFrame swOnly;
    Plug(swOnly, 0, PadKind::Switch);
    CHECK(ActionLabel(*submit, swOnly, 0, PadStyle::Auto) == "A" && ActionLabel(*cancel, swOnly, 0, PadStyle::Auto) == "B");
    CHECK(ActionLabel(*jump, swOnly, 0, PadStyle::Auto) == "B");  // (ジャンプは下のボタン: Switch の B)
    InputFrame psOnly;
    Plug(psOnly, 0, PadKind::PlayStation);
    CHECK(ActionLabel(*submit, psOnly, 0, PadStyle::Auto) == "×" && ActionLabel(*submit, InputFrame{}, 0, PadStyle::Auto) == "Enter");
    CHECK(ActionLabel(InputAction{"Nothing", {}}, psOnly, 0, PadStyle::Auto).empty());
}

RM_TEST(Input_StickWays_UiDownNotDownWhenPushedUp) {
    std::array<float, kPadControls> pad{};
    pad[At(InputControl::PadLeftStickX)] = -0.7f;
    pad[At(InputControl::PadLeftStickY)] = 0.9f;
    FillStickWays(pad);
    CHECK(Near(pad[At(InputControl::PadLeftStickLeft)], 0.7f) && pad[At(InputControl::PadLeftStickRight)] == 0);
    CHECK(Near(pad[At(InputControl::PadLeftStickUp)], 0.9f) && pad[At(InputControl::PadLeftStickDown)] == 0);
    // 既定の UIDown は、スティックを上へ倒しても押していない (UIUp は押している)。
    const std::vector<InputAction> list = DefaultInputActions();
    InputFrame f;
    f.pad = pad;
    CHECK(!EvaluateAction(*FindAction(list, kUiDown), f).down && EvaluateAction(*FindAction(list, kUiUp), f).down);
    CHECK(EvaluateAction(*FindAction(list, kUiLeft), f).down && !EvaluateAction(*FindAction(list, kUiRight), f).down);
}

RM_TEST(Input_RawPads_PlayStationAndSwitch) {
    // DualSense: □ × ○ △ ... の順のボタン。× (1 番) を押し、十字キーは右下 (4)、左スティックを右へいっぱい。
    const PadMapping& sony = PadMappingFor(0x054C, 0x0CE6);
    CHECK(sony.kind == PadKind::PlayStation && PadMappingFor(0x054C, 0x09CC).kind == PadKind::PlayStation);
    std::vector<uint8_t> buttons(14, 0);
    buttons[1] = 1;  // ×
    buttons[9] = 1;  // Options
    const std::vector<double> axes{1.0, 0.5, 0.5, 1.0, 0.0, 0.0};  // 左x 左y 右x L2 R2 右y (右スティックは上へいっぱい)
    const auto v = MapRawPad(sony, buttons, 4, axes);
    CHECK(v[At(InputControl::PadA)] == 1 && v[At(InputControl::PadB)] == 0 && v[At(InputControl::PadX)] == 0 && v[At(InputControl::PadStart)] == 1);
    CHECK(v[At(InputControl::PadRight)] == 1 && v[At(InputControl::PadDown)] == 1 && v[At(InputControl::PadUp)] == 0 && v[At(InputControl::PadLeft)] == 0);
    CHECK(Near(v[At(InputControl::PadLeftStickX)], 1) && v[At(InputControl::PadLeftStickY)] == 0 && Near(v[At(InputControl::PadLeftStickRight)], 1));
    CHECK(Near(v[At(InputControl::PadRightStickY)], 1) && Near(v[At(InputControl::PadRightStickUp)], 1));
    CHECK(Near(v[At(InputControl::PadLT)], 1) && v[At(InputControl::PadRT)] == 0);
    // Switch の Pro コントローラー: B A Y X の順 (場所で: B が下)。A (1 番) は右のボタン、ZR はボタン。
    const PadMapping& sw = PadMappingFor(0x057E, 0x2009);
    CHECK(sw.kind == PadKind::Switch);
    std::vector<uint8_t> sb(14, 0);
    sb[1] = 1;  // A
    sb[7] = 1;  // ZR
    const auto s = MapRawPad(sw, sb, 0, std::vector<double>{0.5, 0.0, 0.5, 0.5});  // 左スティックを上へ
    CHECK(s[At(InputControl::PadB)] == 1 && s[At(InputControl::PadA)] == 0 && s[At(InputControl::PadRT)] == 1);
    CHECK(Near(s[At(InputControl::PadLeftStickY)], 1) && s[At(InputControl::PadUp)] == 0);
    // ほかのメーカー: 種類 Other。足りないボタン・軸は押していない / 真ん中。
    const auto o = MapRawPad(PadMappingFor(0x1234, 1), std::vector<uint8_t>{}, 0, std::vector<double>{});
    CHECK(PadMappingFor(0x1234, 1).kind == PadKind::Other && std::all_of(o.begin(), o.end(), [](float x) { return x == 0; }));
}

RM_TEST(Input_PadSlots_KeptWhilePluggedIn) {
    using Slots = std::array<std::string, kPlayers>;
    // Xbox は XInput の番号へ、ほかは最初の空きへ。
    const std::vector<PadSeat> first{{"wgi:ps", -1}, {"xinput:0", 0}};
    const Slots a = AssignSlots({}, first);
    CHECK(a[0] == "xinput:0" && a[1] == "wgi:ps" && a[2].empty());
    // 1 つ目を抜いても、ほかの番号は変わらない。もう一度つなぐと、空いた番号へ。
    const Slots b = AssignSlots(a, std::vector<PadSeat>{{"wgi:ps", -1}});
    CHECK(b[0].empty() && b[1] == "wgi:ps");
    const Slots c = AssignSlots(b, std::vector<PadSeat>{{"wgi:sw", -1}, {"wgi:ps", -1}});
    CHECK(c[0] == "wgi:sw" && c[1] == "wgi:ps");
    // 入りたい番号がふさがっている: 最初の空き。5 つ目は待つ。
    const Slots d = AssignSlots(c, std::vector<PadSeat>{{"wgi:sw", -1}, {"wgi:ps", -1}, {"xinput:1", 1}, {"xinput:0", 0}, {"wgi:x", -1}});
    CHECK(d[0] == "wgi:sw" && d[1] == "wgi:ps" && d[2] == "xinput:1" && d[3] == "xinput:0");
    // Xbox のパッドだけなら、番号は XInput の番号と同じ (今までどおり)。
    const Slots e = AssignSlots({}, std::vector<PadSeat>{{"xinput:2", 2}, {"xinput:0", 0}});
    CHECK(e[0] == "xinput:0" && e[1].empty() && e[2] == "xinput:2");
}

RM_TEST(Input_PlayerPads_SwapAndArrange) {
    PlayerPads pads = kPadsInOrder;
    // 1P にパッド 3 を: パッド 3 を使っていた 3P は 1P の前のパッド (1) へ。
    CHECK(SetPlayerPad(pads, 0, 2) && (pads == PlayerPads{2, 1, 0, 3}));
    CHECK(!SetPlayerPad(pads, 4, 0) && !SetPlayerPad(pads, 0, -1) && (pads == PlayerPads{2, 1, 0, 3}));
    // 並べ替え: 1P はパッド 3 のもの。全員分は変わらない。
    InputFrame f;
    Plug(f, 2, PadKind::PlayStation, InputControl::PadA, 1);
    ArrangePlayers(f, pads);
    CHECK(f.padConnected[0] == 1 && f.padKind[0] == PadKind::PlayStation && f.pads[0][At(InputControl::PadA)] == 1);
    CHECK(f.padConnected[2] == 0 && f.pad[At(InputControl::PadA)] == 1);
    // スクリプトの部品から: 2P にパッド 1 を付けると、パッド 1 の × は 2P のもの (同じフレームから)。
    ScriptWorld w;
    const std::vector<InputAction> list = DefaultInputActions();
    w.actions = &list;
    InputFrame raw;
    Plug(raw, 0, PadKind::PlayStation, InputControl::PadA, 1);
    w.readInput = [&] { return raw; };
    w.ReadInput();
    const RmApi api = MakeScriptApi(w);
    const auto* in = static_cast<const RmInputApi3*>(api.part(api.ctx, RM_PART_INPUT, RM_PART_INPUT_VERSION3));
    CHECK(in != nullptr);
    if (!in) return;
    CHECK(in->v2.down(api.ctx, "Jump", 0) == 1 && in->v2.down(api.ctx, "Jump", 1) == 0 && in->padKind(api.ctx, 0) == 2);
    CHECK(in->setPlayerPad(api.ctx, 1, 0) == 1 && in->playerPad(api.ctx, 1) == 0 && in->playerPad(api.ctx, 0) == 1);
    CHECK(in->v2.down(api.ctx, "Jump", 1) == 1 && in->v2.down(api.ctx, "Jump", 0) == 0 && in->padKind(api.ctx, 1) == 2 && in->padKind(api.ctx, 0) == 0);
    CHECK(in->v2.pressed(api.ctx, "Jump", 1) == 1);  // (前のフレームが無い: 今押した)
    w.ReadInput();
    CHECK(in->v2.pressed(api.ctx, "Jump", 1) == 0 && in->v2.down(api.ctx, "Jump", 1) == 1);  // (付け替えの後も、押したのは 1 回)
    char buf[16];
    in->controlLabel(api.ctx, static_cast<int32_t>(InputControl::PadB), 1, buf, sizeof(buf));
    CHECK(std::string(buf) == "○");
    in->actionLabel(api.ctx, "UISubmit", 1, buf, sizeof(buf));
    CHECK(std::string(buf) == "×");
    w.padStyle = PadStyle::Switch;  // (ゲームの設定の ボタンの表示)
    CHECK(in->shownPadKind(api.ctx, 1) == 3);
    in->controlLabel(api.ctx, static_cast<int32_t>(InputControl::PadB), 1, buf, sizeof(buf));
    CHECK(std::string(buf) == "A");
    w.confirm = ConfirmButton::Right;  // 右で決定: このフレームから (並べ直したときに入る)
    w.ReadInput();
    CHECK(in->v2.down(api.ctx, "UICancel", 1) == 1 && in->v2.down(api.ctx, "UISubmit", 1) == 0 && in->v2.down(api.ctx, "Jump", 1) == 1);
}
