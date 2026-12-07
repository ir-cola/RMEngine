// 簡易移動・簡易カメラ (docs/NEXT_DESIGN.md 5・6) のテスト: 簡易操作の計算 (sdk/RMEasy.h、ヘッダーのみ)、
// マウスの v2 (カーソルを隠す・閉じ込める)、後から標準に足したアクション (Run / LookX / LookY)、
// プラグインに一緒にコンパイルしたテンプレートのスクリプト (builtin_scripts)、「自分のスクリプトにする」の
// 名前の検査・写すときの書き換え・部品の置き換え。

#include "Test.h"

#include "base/Math.h"
#include "core/RuntimeRegistry.h"
#include "core/reflect/Data.h"
#include "rm_engine/easy_controls_x_3d/runtime/Id.h"
#include "rm_engine/easy_controls_x_3d/runtime/Register.h"
#include "rm_engine/game_production/editor/OwnScript.h"
#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"
// (エンジンのヘッダーの後に: TestScriptMath.cpp と同じ)
#include "rm_engine/game_production/runtime/sdk/RMMath.h"
#include "rm_engine/easy_controls/runtime/sdk/RMEasy.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_production;

namespace {

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }

std::string ReadTemplateScript(const char* name) {
    std::ifstream in(rmtest::RepoRoot() / "plugins" / "rm_engine" / "easy_controls_x_3d" / "scripts" / name, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// コメントを除いたコード (// から行の終わりまでを消す。文字列の中の // はテンプレートに無い)。
std::string CodeOnly(const std::string& text) {
    std::string out;
    size_t i = 0;
    while (i < text.size()) {
        const size_t slash = text.find("//", i);
        if (slash == std::string::npos) {
            out += text.substr(i);
            break;
        }
        out += text.substr(i, slash - i);
        const size_t nl = text.find('\n', slash);
        if (nl == std::string::npos) break;
        i = nl;
    }
    return out;
}

}  // namespace

// 一人称のカメラと体の約束 (RMEasy.h): イベントで向きを知らせる。型の名前を見ないので、写して名前を変えたカメラでも通じる。
RM_TEST(Easy_FirstPersonContract) {
    easy::FirstPersonLink link;
    float yaw = -1;
    CHECK(!easy::TakeFirstPerson(link, 7, &yaw) && yaw == -1);  // 何も聞いていない
    easy::HearFirstPerson(link, "Damage", 3, 7);                   // ほかのイベント: 何もしない
    CHECK(!easy::TakeFirstPerson(link, 7, &yaw));
    easy::HearFirstPerson(link, easy::kFirstPersonEvent, 135, 7);
    CHECK(easy::TakeFirstPerson(link, 7, &yaw) && Near(yaw, 135));
    CHECK(!easy::TakeFirstPerson(link, 7, &yaw));  // 1 回だけ (カメラが送り続ける間だけ向く)
    easy::HearFirstPerson(link, easy::kFirstPersonEvent, 20, 9);  // 映していないカメラ: 向かない
    CHECK(!easy::TakeFirstPerson(link, 7, &yaw));
    easy::HearFirstPerson(link, easy::kFirstPersonEvent, 20, 9);  // 映しているカメラが分からない: 向く
    CHECK(easy::TakeFirstPerson(link, 0, &yaw) && Near(yaw, 20));

    // 本物のテンプレート: 簡易カメラは約束のイベントを送り、簡易移動はそれを聞く。簡易移動のコードは簡易カメラの型を見ない。
    const std::string camH = ReadTemplateScript("EasyCamera.h"), camCpp = ReadTemplateScript("EasyCamera.cpp");
    const std::string moveH = ReadTemplateScript("EasyMove.h"), moveCpp = ReadTemplateScript("EasyMove.cpp");
    CHECK(!camCpp.empty() && !moveCpp.empty());
    CHECK(camCpp.find("rm::Events::SendTo(follow, rm::easy::kFirstPersonEvent, yaw)") != std::string::npos);
    CHECK(moveCpp.find("rm::easy::HearFirstPerson(") != std::string::npos && moveCpp.find("rm::easy::TakeFirstPerson(") != std::string::npos);
    CHECK(CodeOnly(moveH + moveCpp).find("EasyCamera") == std::string::npos);
    // 「自分のスクリプトにする」で MyEasyCamera に写しても、送るものは同じ (約束は rm::easy の名前で、型の名前で変わらない)。
    const TemplateOrigin origin{"rm::easy_controls::EasyCamera", "rm_engine/easy_controls_x_3d", "1"};
    const std::string myCpp = OwnScriptText(camCpp, "MyEasyCamera", origin), myH = OwnScriptText(camH, "MyEasyCamera", origin);
    CHECK(myCpp.find("rm::Events::SendTo(follow, rm::easy::kFirstPersonEvent, yaw)") != std::string::npos);
    CHECK(myCpp.find("void MyEasyCamera::Tick(") != std::string::npos && myH.find("struct MyEasyCamera {") != std::string::npos);
    const std::string myCode = CodeOnly(myH + myCpp);
    for (size_t at = myCode.find("EasyCamera"); at != std::string::npos; at = myCode.find("EasyCamera", at + 1)) {
        CHECK(at >= 2 && myCode.compare(at - 2, 2, "My") == 0);  // 残っているのは新しい名前 (MyEasyCamera・MyEasyCameraKind) だけ
    }
}

RM_TEST(Easy_Accelerate) {
    using rm::Vec2;
    // 止まっている所から 7 m/s へ、0.1 秒で一番速く: 0.05 秒で半分。
    Vec2 v = easy::Accelerate({}, {7, 0}, 7, 0.1f, 0.08f, 1, 0.05f);
    CHECK(Near(v.x, 3.5f) && Near(v.y, 0));
    v = easy::Accelerate(v, {7, 0}, 7, 0.1f, 0.08f, 1, 1.0f);  // 行き過ぎない
    CHECK(Near(v.x, 7));
    // 止まる: decelTime (0.08 秒) の割合。0.04 秒で半分。
    const Vec2 s = easy::Accelerate({7, 0}, {}, 7, 0.1f, 0.08f, 1, 0.04f);
    CHECK(Near(s.x, 3.5f));
    // 0 秒: すぐ。空中 (control 0.5): 半分しか変わらない。control 0: 変わらない。
    CHECK(Near(easy::Accelerate({}, {0, 4}, 7, 0, 0, 1, 0.016f).y, 4));
    CHECK(Near(easy::Accelerate({}, {0, 4}, 7, 0, 0, 0.5f, 0.016f).y, 2));
    CHECK(Near(easy::Accelerate({1, 2}, {0, 4}, 7, 0.1f, 0.1f, 0, 0.016f).x, 1));
    CHECK(Near(easy::Accelerate({1, 2}, {0, 4}, 7, 0.1f, 0.1f, 1, 0).x, 1));  // dt 0: 変わらない
}

RM_TEST(Easy_JumpSpeedAndRules) {
    // 1.2 m を重力 9.81 で: v² = 2gh。向きは問わない。0 の高さ・重力: 跳ばない。
    CHECK(Near(easy::JumpSpeed(1.2f, 9.81f), std::sqrt(2 * 9.81f * 1.2f)) && Near(easy::JumpSpeed(1.2f, -9.81f), easy::JumpSpeed(1.2f, 9.81f)));
    CHECK(easy::JumpSpeed(0, 9.81f) == 0 && easy::JumpSpeed(1, 0) == 0);

    const easy::JumpRules rules{0.1f, 0.1f, 1};
    const float dt = 1.0f / 60;
    // 地面で押す: 地面のジャンプ。直後は物理がまだ地面と言っても 2 回目は跳ばない (groundLock)。
    easy::JumpState s;
    CHECK(easy::StepJump(s, rules, true, true, dt) == easy::JumpKind::Ground);
    CHECK(easy::StepJump(s, rules, true, false, dt) == easy::JumpKind::None);
    // 空中でもう一度押す: 空中ジャンプ (1 回だけ)。
    for (int i = 0; i < 10; ++i) easy::StepJump(s, rules, false, false, dt);
    CHECK(easy::StepJump(s, rules, false, true, dt) == easy::JumpKind::Air);
    CHECK(easy::StepJump(s, rules, false, true, dt) == easy::JumpKind::None);
    // 着いたら空中ジャンプの回数が戻る。
    for (int i = 0; i < 10; ++i) easy::StepJump(s, rules, true, false, dt);
    CHECK(s.airJumpsUsed == 0);

    // コヨーテタイム: 崖から落ちて 0.05 秒後なら地面のジャンプ。0.2 秒後は空中ジャンプ (残っていれば)。
    easy::JumpState c;
    easy::StepJump(c, rules, true, false, dt);
    for (int i = 0; i < 3; ++i) easy::StepJump(c, rules, false, false, dt);
    CHECK(easy::StepJump(c, rules, false, true, dt) == easy::JumpKind::Ground);
    easy::JumpState late;
    easy::StepJump(late, rules, true, false, dt);
    for (int i = 0; i < 12; ++i) easy::StepJump(late, rules, false, false, dt);
    CHECK(easy::StepJump(late, rules, false, true, dt) == easy::JumpKind::Air);

    // 先行入力: 着く 0.05 秒前に押した (空中ジャンプなし) - 着いたフレームに跳ぶ。0.2 秒前なら跳ばない。
    const easy::JumpRules noAir{0.1f, 0.1f, 0};
    easy::JumpState b;
    for (int i = 0; i < 30; ++i) easy::StepJump(b, noAir, false, false, dt);
    CHECK(easy::StepJump(b, noAir, false, true, dt) == easy::JumpKind::None);
    for (int i = 0; i < 2; ++i) easy::StepJump(b, noAir, false, false, dt);
    CHECK(easy::StepJump(b, noAir, true, false, dt) == easy::JumpKind::Ground);
    easy::JumpState early;
    for (int i = 0; i < 30; ++i) easy::StepJump(early, noAir, false, false, dt);
    easy::StepJump(early, noAir, false, true, dt);
    for (int i = 0; i < 12; ++i) easy::StepJump(early, noAir, false, false, dt);
    CHECK(easy::StepJump(early, noAir, true, false, dt) == easy::JumpKind::None);
}

RM_TEST(Easy_CameraDirections) {
    // ヨー: +Z が 0、+X が 90。
    CHECK(Near(easy::YawOf(0, 1), 0) && Near(easy::YawOf(1, 0), 90) && Near(easy::YawOf(0, -1), 180));
    // カメラが +X (ヨー 90) を向いている: 前に倒すと +X、右に倒すと -Z (左手系: +X を前にすると右は -Z)。
    const rm::Vec2 fwd = easy::CameraRelative(0, 1, 90);
    CHECK(Near(fwd.x, 1) && Near(fwd.y, 0));
    const rm::Vec2 right = easy::CameraRelative(1, 0, 90);
    CHECK(Near(right.x, 0) && Near(right.y, -1));
    const rm::Vec2 diag = easy::CameraRelative(1, 1, 0);  // 斜め: 長さは 1 まで
    CHECK(Near(rm::Length(diag), 1));
    // 見る向きはエンジンの Transform の回転 (pitch, yaw, 0) の +Z と同じ。
    for (const auto [yaw, pitch] : {std::pair{0.0f, 0.0f}, std::pair{90.0f, 0.0f}, std::pair{30.0f, 20.0f}, std::pair{-120.0f, -45.0f}}) {
        const rm::Vec3 f = easy::Forward(yaw, pitch);
        const rm::Vec3 e = space3d::TransformDirection(space3d::RotationMatrix({pitch, yaw, 0}), rm::Vec3{0, 0, 1});
        CHECK(Near(f.x, e.x) && Near(f.y, e.y) && Near(f.z, e.z));
    }
    CHECK(Near(easy::Forward(0, 90).y, -1));  // + で下を向く
    CHECK(Near(easy::ClampPitch(80, 70, 60), 60) && Near(easy::ClampPitch(-80, 70, 60), -70) && Near(easy::ClampPitch(10, 70, 60), 10));
    CHECK(Near(easy::ClampPitch(100, 200, 200), 89));  // 真上・真下にはしない
}

RM_TEST(Easy_LookSmoothPullIn) {
    CHECK(Near(easy::LookDelta(10, 0, 0.15f, 180, 0.016f), 1.5f) && Near(easy::LookDelta(0, 1, 0.15f, 180, 0.5f), 90));
    CHECK(Near(easy::LookDelta(0, 1, 0.15f, 180, -1), 0));
    // なめらかに追う: 時間で決まる (半分のフレームを 2 回 = 1 フレーム)。0 秒: すぐ。
    const float one = easy::SmoothFactor(0.02f, 0.1f);
    const float halfTwice = 1 - (1 - easy::SmoothFactor(0.01f, 0.1f)) * (1 - easy::SmoothFactor(0.01f, 0.1f));
    CHECK(Near(one, halfTwice) && one > 0 && one < 1);
    CHECK(easy::SmoothFactor(0.02f, 0) == 1 && easy::SmoothFactor(0, 0.1f) == 0);
    // 壁の手前へ: 当たらなければそのまま、当たれば当たった距離 (近すぎない)。
    CHECK(Near(easy::PullIn(4, false, 1, 0.3f), 4) && Near(easy::PullIn(4, true, 1.5f, 0.3f), 1.5f));
    CHECK(Near(easy::PullIn(4, true, 0.1f, 0.3f), 0.3f) && Near(easy::PullIn(4, true, 9, 0.3f), 4) && Near(easy::PullIn(0.2f, true, 0.0f, 0.3f), 0.2f));
}

RM_TEST(Easy_MouseLockAndHide) {
    ScriptWorld w;
    const RmApi api = MakeScriptApi(w);
    const auto* mouse = static_cast<const RmMouseApi2*>(api.part(api.ctx, RM_PART_MOUSE, RM_PART_MOUSE_VERSION2));
    CHECK(mouse != nullptr);
    if (!mouse) return;
    CHECK(api.part(api.ctx, RM_PART_MOUSE, RM_PART_MOUSE_VERSION) != nullptr);  // v1 もそのまま
    CHECK(mouse->visible(api.ctx) == 1 && mouse->locked(api.ctx) == 0);
    mouse->setVisible(api.ctx, 0);
    mouse->setLocked(api.ctx, 1);
    CHECK(!w.cursorVisible && w.CursorLocked() && mouse->locked(api.ctx) == 1);
    // 閉じ込めている間の動いた量は、ホストが読んだもの (カーソルは真ん中に戻るので、位置の差ではない)。
    float d[2];
    w.SetPointer(Vec2{640, 360}, {1280, 720}, Vec2{0, 0});
    w.SetPointer(Vec2{640, 360}, {1280, 720}, Vec2{12, -3});
    mouse->v1.delta(api.ctx, d);
    CHECK(d[0] == 12 && d[1] == -3);
    // ホストが放した (窓が前でない・Esc): locked は 0。スクリプトがもう一度閉じ込めると戻る。
    w.cursorReleased = true;
    CHECK(mouse->locked(api.ctx) == 0 && !w.CursorLocked());
    mouse->setLocked(api.ctx, 1);
    CHECK(mouse->locked(api.ctx) == 1);
    // シーンを替える・Play を止める: 元に戻る。
    w.ResetCursor();
    CHECK(w.cursorVisible && !w.CursorLocked() && mouse->visible(api.ctx) == 1);
}

RM_TEST(Easy_LaterStandardActions) {
    // 標準に Run / LookX / LookY がある。前に作ったゲームの設定 (それが無い一覧) でも標準の割り当てで読む。
    const std::vector<InputAction> list = DefaultInputActions();
    CHECK(FindAction(list, "Run") && FindAction(list, "LookX") && FindAction(list, "LookY"));
    std::vector<InputAction> old;
    for (const InputAction& a : list) {
        if (a.name != "Run" && a.name != "LookX" && a.name != "LookY") old.push_back(a);
    }
    ScriptWorld w;
    int told = 0;
    w.log = [&](int, std::string_view) { ++told; };
    w.actions = &old;
    CHECK(w.Action("Run") != nullptr && w.Action("LookX") != nullptr && told == 0);
    CHECK(w.Action("NoSuchAction") == nullptr && told == 1);
}

RM_TEST(Easy_BuiltinTemplateScripts) {
    RuntimeRegistry reg;
    reg.BeginPlugin(easy_controls_x_3d::kPluginId.Id());
    easy_controls_x_3d::RegisterRuntime(reg);
    reg.EndPlugin();
    const std::vector<BuiltinScripts> builtins = BuiltinScriptsOf(reg);
    CHECK(builtins.size() == 1 && builtins[0].plugin == easy_controls_x_3d::kPluginId.Id());
    const auto names = BuiltinScriptNames(builtins);
    const auto has = [&](std::string_view n) {
        return std::any_of(names.begin(), names.end(), [&](const auto& p) { return p.first == n; });
    };
    CHECK(has("rm::easy_controls::EasyMove") && has("rm::easy_controls::EasyCamera"));

    ScriptWorld w;
    const RmApi api = MakeScriptApi(w);
    ScriptModule m;
    CHECK(m.SetBuiltins(builtins, api).empty());
    CHECK(m.Loaded() && !m.DllLoaded());
    const ScriptType* move = m.Find("rm::easy_controls::EasyMove");
    CHECK(move != nullptr && m.BuiltinOf("rm::easy_controls::EasyMove") && m.BuiltinOf("rm::easy_controls::EasyMove")->plugin == easy_controls_x_3d::kPluginId.Id());
    CHECK(m.BuiltinOf("EasyMove") == nullptr);
    if (move) {
        CHECK(std::string_view(move->desc.label) == "簡易移動");
        const bool walk = std::any_of(move->fields.begin(), move->fields.end(), [](const reflect::FieldDesc& f) { return std::string_view(f.name) == "walkSpeed"; });
        CHECK(walk);
    }
    // DLL を外しても (ホットリロード) テンプレートは残る。
    m.Unload();
    const auto types = m.Types();
    CHECK(std::any_of(types.begin(), types.end(), [](const reflect::TypeDesc* t) { return std::string_view(t->name) == "rm::easy_controls::EasyCamera"; }));

    // シーンの部品になる (保存の名前は rm::easy_controls::…)。
    Scene s;
    s.SetComponentTypes(types, types);
    const int e = s.Create("プレイヤー");
    const reflect::TypeDesc* cam = nullptr;
    for (const reflect::TypeDesc* t : types) {
        if (std::string_view(t->name) == "rm::easy_controls::EasyMove") cam = t;
    }
    CHECK(cam != nullptr && cam && s.AddComponent(e, *cam));
    const std::string saved = json::Write(s.Save());
    CHECK(saved.find("rm::easy_controls::EasyMove") != std::string::npos);
}

RM_TEST(Easy_OwnScriptName) {
    const std::vector<std::string> taken{"rm::easy_controls::EasyMove", "Player", "space3d::Transform"};
    CHECK(CheckOwnScriptName("MyEasyMove", taken) == OwnNameError::None);
    CHECK(CheckOwnScriptName("_mine2", taken) == OwnNameError::None);
    CHECK(CheckOwnScriptName("", taken) == OwnNameError::Empty);
    CHECK(CheckOwnScriptName("2Move", taken) == OwnNameError::NotIdentifier);
    CHECK(CheckOwnScriptName("My Move", taken) == OwnNameError::NotIdentifier);
    CHECK(CheckOwnScriptName("移動", taken) == OwnNameError::NotIdentifier);
    CHECK(CheckOwnScriptName("class", taken) == OwnNameError::Keyword && CheckOwnScriptName("rm", taken) == OwnNameError::Keyword);
    CHECK(CheckOwnScriptName("__x", taken) == OwnNameError::Keyword && CheckOwnScriptName("_Big", taken) == OwnNameError::Keyword);
    CHECK(CheckOwnScriptName("EasyMove", taken) == OwnNameError::Taken);  // テンプレートの短い名前
    CHECK(CheckOwnScriptName("player", taken) == OwnNameError::Taken);    // 大文字と小文字は区別しない (ファイル名)
    CHECK(CheckOwnScriptName("Transform", taken) == OwnNameError::Taken);
    CHECK(CheckOwnScriptName(std::string(65, 'a'), taken) == OwnNameError::TooLong);
    CHECK(ShortTypeName("rm::easy_controls::EasyMove") == "EasyMove" && TypeNamespace("rm::easy_controls::EasyMove") == "rm::easy_controls");
    CHECK(ShortTypeName("Player") == "Player" && TypeNamespace("Player").empty());
}

RM_TEST(Easy_OwnScriptText) {
    const TemplateOrigin origin{"rm::easy_controls::EasyCamera", "rm_engine/easy_controls_x_3d", "3"};
    const std::string header =
        "// RM-TEMPLATE-BEGIN\r\n"
        "// テンプレートです。書き換えないでください。\r\n"
        "// RM-TEMPLATE-END\r\n"
        "// 説明: self.Get<rm::easy_controls::EasyCamera>()\r\n"
        "#pragma once\r\n"
        "#include \"RM.h\"\r\n"
        "namespace rm::easy_controls {\r\n"
        "RM_ENUM()\r\n"
        "enum class EasyCameraKind { A, B };\r\n"
        "RM_SCRIPT(Label=\"簡易カメラ\")\r\n"
        "struct EasyCamera {\r\n"
        "    RM_PROPERTY(Edit, Label=\"種類\") EasyCameraKind kind = EasyCameraKind::B;\r\n"
        "    rm::Vec3 pivot;  // NotEasyCamera は変えない\r\n"
        "};\r\n"
        "}  // namespace rm::easy_controls\r\n";
    const std::string out = OwnScriptText(header, "MyCam", origin);
    CHECK(out.find("RM-TEMPLATE") == std::string::npos && out.find("書き換えないでください") == std::string::npos);
    CHECK(out.find("rm::easy_controls::EasyCamera (プラグイン rm_engine/easy_controls_x_3d の版 3)") != std::string::npos);
    CHECK(out.find("self.Get<MyCam>()") != std::string::npos);
    CHECK(out.find("namespace rm::easy_controls") == std::string::npos);
    CHECK(out.find("enum class MyCamKind { A, B };") != std::string::npos && out.find("MyCamKind kind = MyCamKind::B;") != std::string::npos);
    CHECK(out.find("RM_SCRIPT(Label=\"MyCam\")") != std::string::npos && out.find("struct MyCam {") != std::string::npos);
    CHECK(out.find("Label=\"種類\"") != std::string::npos && out.find("rm::Vec3 pivot") != std::string::npos);
    CHECK(out.find("NotEasyCamera") != std::string::npos);  // 識別子の途中は変えない
    CHECK(out.find("\r\n") != std::string::npos && out.find("\r\r") == std::string::npos);
    // .cpp: 自分のヘッダーは新しい名前、ほかのテンプレート (EasyMove から見た EasyCamera) は SDK のまま。
    const TemplateOrigin moveOrigin{"rm::easy_controls::EasyMove", "rm_engine/easy_controls_x_3d", "1"};
    const std::string cpp =
        "#include \"EasyMove.h\"\n#include \"EasyCamera.h\"\nnamespace rm::easy_controls {\n"
        "void EasyMove::Tick(rm::Entity self, float dt) {\n    using rm::easy_controls::EasyCamera;\n"
        "    if (rm::easy_controls::EasyCameraKind::FirstPerson == k) {}\n}\n}  // namespace rm::easy_controls\n";
    const std::string moved = OwnScriptText(cpp, "Walker", moveOrigin);
    CHECK(moved.find("#include \"Walker.h\"") != std::string::npos && moved.find("#include \"EasyCamera.h\"") != std::string::npos);
    CHECK(moved.find("void Walker::Tick(rm::Entity self, float dt)") != std::string::npos);
    CHECK(moved.find("using rm::easy_controls::EasyCamera;") != std::string::npos);
    CHECK(moved.find("rm::easy_controls::EasyCameraKind::FirstPerson") != std::string::npos);
    CHECK(moved.find("namespace rm::easy_controls {") == std::string::npos && moved.find("\r") == std::string::npos);
}

RM_TEST(Easy_RetypeComponentsKeepsValues) {
    // 置き換え先の型がまだ分からなくても (読めない部品として) 値はそのまま運ばれる。Prefab から来た物は飛ばす。
    RuntimeRegistry reg;
    reg.BeginPlugin(easy_controls_x_3d::kPluginId.Id());
    easy_controls_x_3d::RegisterRuntime(reg);
    reg.EndPlugin();
    ScriptWorld w;
    const RmApi api = MakeScriptApi(w);
    ScriptModule m;
    m.SetBuiltins(BuiltinScriptsOf(reg), api);
    const auto types = m.Types();
    Scene s;
    s.SetComponentTypes(types, types);
    const reflect::TypeDesc* move = nullptr;
    for (const reflect::TypeDesc* t : types) {
        if (std::string_view(t->name) == "rm::easy_controls::EasyMove") move = t;
    }
    CHECK(move != nullptr);
    if (!move) return;
    const int a = s.Create("a"), b = s.Create("b"), p = s.Create("p");
    for (const int id : {a, b, p}) s.AddComponent(id, *move);
    // 値を 1 つ変える (保存して書き換えて読み戻す)。
    {
        Component& c = s.Find(a)->components.back();
        json::Value cj = Scene::SaveComponent(c);
        json::Value data = cj.Get("data");
        data.Set("walkSpeed", json::Value(9.5));
        cj.Set("data", std::move(data));
        c = s.LoadComponent(cj, true, "a", nullptr);
    }
    s.Find(p)->prefab.source = 3;  // Prefab から来た物
    const std::vector<int> ids{a, b, p};
    size_t skipped = 0;
    const size_t done = RetypeComponents(s, ids, "rm::easy_controls::EasyMove", "MyEasyMove", nullptr, &skipped);
    CHECK(done == 2 && skipped == 1);
    const Component* ca = s.Find(a)->FindComponent("MyEasyMove");
    CHECK(ca != nullptr && s.Find(a)->FindComponent("rm::easy_controls::EasyMove") == nullptr);
    CHECK(s.Find(p)->FindComponent("rm::easy_controls::EasyMove") != nullptr);
    if (ca) {
        const json::Value saved = Scene::SaveComponent(*ca);
        CHECK(saved.Get("type").AsString() == "MyEasyMove" && Near(static_cast<float>(saved.Get("data").Get("walkSpeed").AsDouble()), 9.5f));
    }
}
