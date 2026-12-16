// キー設定の画面のテスト (runtime/KeyConfig と、入力の部品の版 4)。行 (アクションと向き) と列 (キー / パッド) の
// 割り当ての見つけ方と入れ方 (スティックの軸まるごとは列に出さない)、同じボタンを使う所の数え方 (UI のアクションは
// 数えない・軸まるごとは 2 つの向き)、押されるのを待つ間はゲームと UI に入力を渡さないこと。

#include "Test.h"

#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/KeyConfig.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <string>
#include <vector>

#include "platform/Win.h"

using namespace rm;
using namespace rm::game_production;

namespace {

const InputAction& Named(const std::vector<InputAction>& list, std::string_view name) { return *FindAction(list, name); }
InputAction& Named(std::vector<InputAction>& list, std::string_view name) { return *const_cast<InputAction*>(FindAction(list, name)); }

}  // namespace

RM_TEST(KeyConfig_DevicesAndStickWays) {
    BindDevice d = BindDevice::Pad;
    CHECK(DeviceOf(InputControl::Space, &d) && d == BindDevice::Keys);
    CHECK(DeviceOf(InputControl::MouseLeft, &d) && d == BindDevice::Keys);
    CHECK(DeviceOf(InputControl::PadRT, &d) && d == BindDevice::Pad);
    CHECK(!DeviceOf(InputControl::None, &d) && !DeviceOf(static_cast<InputControl>(0x500), &d));
    CHECK(IsStickAxis(InputControl::PadLeftStickX) && IsStickAxis(InputControl::PadRightStickY) && !IsStickAxis(InputControl::PadLeftStickLeft));
    CHECK(AsButton(InputControl::PadLeftStickX, -1) == InputControl::PadLeftStickLeft);
    CHECK(AsButton(InputControl::PadLeftStickY, 1) == InputControl::PadLeftStickUp);
    CHECK(AsButton(InputControl::PadRightStickX, 1) == InputControl::PadRightStickRight);
    CHECK(AsButton(InputControl::PadA, -1) == InputControl::PadA && AsButton(InputControl::Space, 1) == InputControl::Space);
}

RM_TEST(KeyConfig_RowBindings_SkipWholeStickAxes) {
    std::vector<InputAction> list = DefaultInputActions();
    const InputAction& moveX = Named(list, "MoveX");  // ← -1、→ 1、A -1、D 1、左スティックの左右 1、十字 ← -1、十字 → 1
    CHECK(RowBindingIndex(moveX, -1, BindDevice::Keys) == 0 && RowBindingIndex(moveX, 1, BindDevice::Keys) == 1);
    CHECK(RowBindingIndex(moveX, -1, BindDevice::Pad) == 5 && RowBindingIndex(moveX, 1, BindDevice::Pad) == 6);  // (軸まるごとは飛ばす)
    CHECK(RowBindingIndex(Named(list, "Jump"), 1, BindDevice::Pad) == 1);
    CHECK(RowBindingIndex(Named(list, "LookX"), 1, BindDevice::Pad) == -1);  // (右スティックの軸だけ)
    CHECK(RowBindingIndex(Named(list, "LookX"), 1, BindDevice::Keys) == -1);

    // 左へのキーを J に: 前の ← と置き換え、向きは行のもの。ほかの割り当てはそのまま。
    InputAction& mx = Named(list, "MoveX");
    CHECK(SetRowBinding(mx, -1, BindDevice::Keys, static_cast<InputControl>('J')));
    CHECK(mx.bindings.size() == 7 && mx.bindings[0].control == static_cast<InputControl>('J') && mx.bindings[0].scale == -1);
    CHECK(mx.bindings[2].control == InputControl::A);
    // 列の機器のものでないもの・軸まるごとは入れない。
    CHECK(!SetRowBinding(mx, -1, BindDevice::Keys, InputControl::PadA));
    CHECK(!SetRowBinding(mx, -1, BindDevice::Pad, InputControl::PadLeftStickX));
    CHECK(!SetRowBinding(mx, -1, BindDevice::Pad, InputControl::None));
    // 割り当てが無い列: 足す (向きは行のもの)。
    InputAction& look = Named(list, "LookX");
    CHECK(SetRowBinding(look, -1, BindDevice::Pad, InputControl::PadLB));
    CHECK(look.bindings.size() == 2 && look.bindings[1].control == InputControl::PadLB && look.bindings[1].scale == -1);
    CHECK(RowBindingIndex(look, -1, BindDevice::Pad) == 1 && RowBindingIndex(look, 1, BindDevice::Pad) == -1);
}

RM_TEST(KeyConfig_PlacesUsing_CountsClashes) {
    std::vector<InputAction> list = DefaultInputActions();
    // Space はジャンプだけ (UISubmit は数えない)。← は MoveX の - (A も同じ所なので 1 つ)。
    std::vector<BindingPlace> p = PlacesUsing(list, InputControl::Space);
    CHECK(p.size() == 1 && p[0].action == "Jump" && p[0].direction == 1);
    CHECK(PlacesUsing(list, InputControl::Left).size() == 1);
    CHECK(PlacesUsing(list, InputControl::Enter).empty() && PlacesUsing(list, InputControl::None).empty());
    // 左スティックを左へ: MoveX の軸まるごとの - の向き。
    p = PlacesUsing(list, InputControl::PadLeftStickLeft);
    CHECK(p.size() == 1 && p[0].action == "MoveX" && p[0].direction == -1);
    // ジャンプのパッドを左スティックの左に: 2 か所 (ぶつかっている)。
    CHECK(SetRowBinding(Named(list, "Jump"), 1, BindDevice::Pad, AsButton(InputControl::PadLeftStickX, -1)));
    CHECK(PlacesUsing(list, InputControl::PadLeftStickLeft).size() == 2);
    // 同じアクションの別の向き (右へのキーを ← に) も別の所。
    CHECK(SetRowBinding(Named(list, "MoveX"), 1, BindDevice::Keys, InputControl::Left));
    p = PlacesUsing(list, InputControl::Left);
    CHECK(p.size() == 2 && p[0].direction == -1 && p[1].direction == 1);
}

RM_TEST(KeyConfig_ReleaseEverything_KeepsPads) {
    InputFrame f;
    f.keys[VK_SPACE] = 1;
    f.pad[0] = 1;
    f.pads[2][3] = 1;
    f.wheel = 2;
    f.padConnected[2] = 1;
    f.padKind[2] = PadKind::PlayStation;
    ReleaseEverything(f);
    CHECK(f.keys[VK_SPACE] == 0 && f.pad[0] == 0 && f.pads[2][3] == 0 && f.wheel == 0);
    CHECK(f.padConnected[2] == 1 && f.padKind[2] == PadKind::PlayStation);
}

RM_TEST(KeyConfig_ScriptApi_HoldInputAndRows) {
    ScriptWorld w;
    const RmApi api = MakeScriptApi(w);
    const auto* in = static_cast<const RmInputApi4*>(api.part(api.ctx, RM_PART_INPUT, RM_PART_INPUT_VERSION4));
    CHECK(in != nullptr);
    if (!in) return;
    const std::vector<InputAction> list = DefaultInputActions();
    w.actions = &list;
    InputFrame f;
    w.readInput = [&] { return f; };
    w.StartInput();

    // 列の割り当てと、その名前。
    CHECK(in->rowControl(api.ctx, "MoveX", -1, 0) == VK_LEFT && in->rowControl(api.ctx, "Jump", 1, 1) == static_cast<int32_t>(InputControl::PadA));
    CHECK(in->rowControl(api.ctx, "Nothing", 1, 0) == 0 && in->rowControl(api.ctx, "Jump", 1, 2) == 0);

    // 待つ: 次のフレームの Enter はゲームにも UI にも届かず (UISubmit も押されていない)、AnyPressed だけが読む。
    in->holdInput(api.ctx);
    f.keys[VK_RETURN] = 1;
    w.ReadInput();
    CHECK(w.inputHeld && in->v3.v2.pressed(api.ctx, "UISubmit", -1) == 0 && w.inputNow.keys[VK_RETURN] == 0);
    float dir = 0;
    CHECK(in->v3.v2.anyPressed(api.ctx, -1, &dir) == VK_RETURN && dir == 1);
    // ジャンプのキーを Enter に (遊ぶ人のもの: 設定のものは変わらない)。
    CHECK(in->setRowControl(api.ctx, "Jump", 1, 0, VK_RETURN, 1) == 1 && in->setRowControl(api.ctx, "Jump", 1, 1, VK_RETURN, 1) == 0);
    CHECK(in->rowControl(api.ctx, "Jump", 1, 0) == VK_RETURN && Named(list, "Jump").bindings[0].control == InputControl::Space);
    // 待つのをやめた次のフレーム: Enter は押したままなので「押した」にならない (決定で画面が先へ進まない)。
    w.ReadInput();
    CHECK(!w.inputHeld && in->v3.v2.pressed(api.ctx, "UISubmit", -1) == 0 && in->v3.v2.down(api.ctx, "Jump", -1) == 1);

    // 使っている所: Enter はジャンプだけ (UISubmit は数えない)。名前と向き。
    char name[32];
    float d = 0;
    CHECK(in->placesUsing(api.ctx, VK_RETURN, 1, 0, name, sizeof(name), &d) == 1 && std::string(name) == "Jump" && d == 1);
    CHECK(in->placesUsing(api.ctx, VK_RETURN, 1, 5, name, sizeof(name), &d) == 1 && name[0] == '\0');
    // パッド: 左スティックを左に倒したもの (AnyPressed の軸と -1) をジャンプに: MoveX の - とぶつかる。
    CHECK(in->setRowControl(api.ctx, "Jump", 1, 1, static_cast<int32_t>(InputControl::PadLeftStickX), -1) == 1);
    CHECK(in->rowControl(api.ctx, "Jump", 1, 1) == static_cast<int32_t>(InputControl::PadLeftStickLeft));
    CHECK(in->placesUsing(api.ctx, static_cast<int32_t>(InputControl::PadLeftStickX), -1, 0, nullptr, 0, nullptr) == 2);
    // 元に戻す (設定のもの)。
    in->v3.v2.resetBindings(api.ctx);
    CHECK(in->rowControl(api.ctx, "Jump", 1, 0) == VK_SPACE);
}
