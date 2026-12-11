// 簡易操作の 2D 版 (docs/NEXT_DESIGN.md 6-d) のテスト: 2D の純粋な計算 (sdk/RMEasy.h: 押す長さでジャンプ・壁で
// 滑り落ちる・左右の向き・上から見る向き・箱の中に留める・カメラの遊びと動ける範囲・先読み)、物理のスクリプト API
// 版 6 (キャラクターの大きさ・縦の速さ)、カメラ (2D) のスクリプト API、プラグインに一緒にコンパイルしたテンプレートの
// スクリプト 3 つ、それらを物理と入力と一緒に本当に動かす (横から: 歩く・跳ぶ・押す長さ・壁ジャンプ・壁で滑る・左右反転、
// 上から: 剛体で動いて壁で止まる・4 方向・低速の印・画面の中、カメラ: 追う・動ける範囲・縦に追わない)。

#include "Test.h"

#include "base/Json.h"
#include "core/RuntimeRegistry.h"
#include "core/reflect/Data.h"
#include "platform/Win.h"
#include "rm_engine/easy_controls_x_2d/runtime/Id.h"
#include "rm_engine/easy_controls_x_2d/runtime/Register.h"
#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/Id.h"
#include "rm_engine/game_x_2d/runtime/Register.h"
#include "rm_engine/game_x_2d/runtime/sdk/RM2DAbi.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/physics/runtime/Register.h"
#include "rm_engine/physics/runtime/sdk/RMPhysicsAbi.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
// (エンジンのヘッダーの後に: TestScriptMath.cpp と同じ)
#include "rm_engine/game_production/runtime/sdk/RMMath.h"
#include "rm_engine/easy_controls/runtime/sdk/RMEasy.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_production;

namespace {

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }
bool Near(Vec2 a, Vec2 b, float eps = 1e-4f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps); }

constexpr float kStep = 1.0f / 60.0f;
const Vec3 kGravity{0, -9.81f, 0};

std::string ReadScript(const char* name) {
    std::ifstream in(rmtest::RepoRoot() / "plugins" / "rm_engine" / "easy_controls_x_2d" / "scripts" / name, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// 2D のゲームを 1 つ、Play のように動かす: 物理・ゲーム制作 × 2D・簡易操作 × 2D の口、テンプレートのスクリプト、
// 標準の入力。フレームごとに スクリプト → 物理の固定ステップ 1 回。
struct Play2D {
    RuntimeRegistry registry;
    ScriptModule module;
    ScriptWorld world;
    RmApi api{};
    Scene scene;
    ScriptRunner runner;
    std::vector<InputAction> actions = DefaultInputActions();
    InputFrame input;
    std::vector<std::string> logs;

    explicit Play2D(const std::string& entities) {
        registry.BeginPlugin(physics::kPluginId.Id());
        physics::RegisterRuntime(registry);
        registry.EndPlugin();
        registry.BeginPlugin(game_x_2d::kPluginId.Id());
        game_x_2d::RegisterRuntime(registry);
        registry.EndPlugin();
        registry.BeginPlugin(easy_controls_x_2d::kPluginId.Id());
        easy_controls_x_2d::RegisterRuntime(registry);
        registry.EndPlugin();
        world.parts = ScriptApiParts(registry);
        world.registry = &registry;
        world.actions = &actions;
        world.screen = {1600, 900};
        world.readInput = [this] { return input; };
        world.log = [this](int, std::string_view text) { logs.emplace_back(text); };
        api = MakeScriptApi(world);
        CHECK(module.SetBuiltins(BuiltinScriptsOf(registry), api).empty());
        std::vector<const reflect::TypeDesc*> types{&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_2d::Camera2D>(),
                                                    &reflect::TypeOf<physics::Collider2D>(), &reflect::TypeOf<physics::Rigidbody>(),
                                                    &reflect::TypeOf<physics::Character>()};
        for (const reflect::TypeDesc* t : module.Types()) types.push_back(t);
        scene.SetComponentTypes(types);
        const auto doc = json::Parse(R"({"kind": "rm_engine.scene", "format": 2, "entities": [)" + entities + "]}");
        CHECK(doc.has_value());
        reflect::Warnings warnings;
        if (doc) scene.Load(*doc, &warnings);
        CHECK(warnings.empty());
        world.scene = &scene;
    }
    Play2D(const Play2D&) = delete;

    void Frames(int n) {
        for (int i = 0; i < n; ++i) {
            runner.Frame(scene, world, module, {}, kStep);  // (入力はここで読む)
            physics::WorldOf(scene).Step(scene, kStep, kGravity, nullptr, nullptr, &registry);
        }
    }
    // 1 フレームだけ押して離す。
    void Tap(int vk) {
        input.keys[static_cast<size_t>(vk)] = 1;
        Frames(1);
        input.keys[static_cast<size_t>(vk)] = 0;
    }
    space2d::Transform2D& T(int id) {
        return *static_cast<space2d::Transform2D*>(scene.Find(id)->FindComponent(reflect::TypeOf<space2d::Transform2D>().name)->value.Get());
    }
    Vec2 At(int id) { return T(id).position; }
    float Vy(int id) { return physics::WorldOf(scene).Velocity(scene, id).value_or(Vec3{}).y; }
    bool Logged(std::string_view part) const {
        return std::any_of(logs.begin(), logs.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; });
    }
};

// 横から見る見本の形: 床 (上面 y = 0、x -20..20)、右の壁 (x 3..4)、プレイヤー (足元 (0, 0.1)・半径 0.35・高さ 1)。
std::string SideScene(const std::string& moveData) {
    return R"(
      {"id": 1, "parent": 0, "name": "プレイヤー", "active": true, "components": [
        {"type": "rm::space2d::Transform2D", "data": {"position": [0, 0.1]}},
        {"type": "rm::physics::Character", "data": {"radius": 0.35, "height": 1.0, "stepHeight": 0.2}},
        {"type": "rm::easy_controls::EasyMoveSide", "data": )" + moveData + R"(}]},
      {"id": 2, "parent": 0, "name": "床", "active": true, "components": [
        {"type": "rm::space2d::Transform2D", "data": {"position": [0, -1], "scale": [40, 2]}},
        {"type": "rm::physics::Collider2D", "data": {}}]},
      {"id": 3, "parent": 0, "name": "壁", "active": true, "components": [
        {"type": "rm::space2d::Transform2D", "data": {"position": [3.5, 10], "scale": [1, 20]}},
        {"type": "rm::physics::Collider2D", "data": {}}]})";
}

}  // namespace

// --- 純粋な計算 ---------------------------------------------------------------------------------------------------
RM_TEST(Easy2D_CutJumpFallFacing) {
    const float g = 9.81f;
    const float full = easy::JumpSpeed(3, g), low = easy::JumpSpeed(1, g);
    CHECK(Near(easy::CutJump(full, 1, g), low));      // 上る途中で離す: 1 m 上る速さまで
    CHECK(Near(easy::CutJump(low * 0.5f, 1, g), low * 0.5f));  // もう遅い: そのまま
    CHECK(Near(easy::CutJump(-2, 1, g), -2));         // 下っている: そのまま
    CHECK(Near(easy::LimitFall(-5, 2), -2) && Near(easy::LimitFall(-1, 2), -1) && Near(easy::LimitFall(3, 2), 3));
    CHECK(Near(easy::LimitFall(-5, 0), -5));          // 0: ゆっくりにしない
    CHECK(easy::FacingOf(1, -0.8f, 3) == -1);          // 入力が勝つ
    CHECK(easy::FacingOf(-1, 0, 2) == 1);              // 入力なし: 動いている向き
    CHECK(easy::FacingOf(-1, 0.05f, 0.2f) == -1);      // どちらも小さい: そのまま
}

RM_TEST(Easy2D_TopDownDirections) {
    CHECK(Near(easy::TopDownDirection(0, 0, 8), Vec2{0, 0}));
    // 自由: そのまま (長さは 1 まで)。
    CHECK(Near(easy::TopDownDirection(0.3f, 0.4f, 0), Vec2{0.3f, 0.4f}));
    CHECK(Near(Length(easy::TopDownDirection(1, 1, 0)), 1));
    // 4 方向: 強く倒した方だけ。長さは残る。
    CHECK(Near(easy::TopDownDirection(0.9f, 0.3f, 4), Vec2{Length(Vec2{0.9f, 0.3f}), 0}));
    CHECK(Near(easy::TopDownDirection(-0.2f, -0.5f, 4), Vec2{0, -Length(Vec2{0.2f, 0.5f})}));
    // 8 方向: 45 度ずつ。
    const Vec2 d = easy::TopDownDirection(1, 0.8f, 8);
    CHECK(Near(d.x, d.y) && Near(Length(d), 1));
    const Vec2 e = easy::TopDownDirection(0.8f, 0.2f, 8);
    CHECK(Near(e.y, 0) && Near(e.x, Length(Vec2{0.8f, 0.2f})));
}

RM_TEST(Easy2D_StayInside) {
    const Vec2 lo{-5, -3}, hi{5, 3};
    CHECK(Near(easy::StayInside({0, 0}, {2, 1}, lo, hi, 0.1f), Vec2{2, 1}));      // 中: そのまま
    CHECK(Near(easy::StayInside({4.9f, 0}, {5, 0}, lo, hi, 0.1f), Vec2{1, 0}));   // 端で止まる (0.1 秒で 0.1 だけ)
    CHECK(Near(easy::StayInside({7, 0}, {0, 0}, lo, hi, 0.5f), Vec2{-4, 0}));     // 外: 中へ戻る
    CHECK(Near(easy::StayInside({1, 0}, {0, 0}, {2, -1}, {0, 1}, 1), Vec2{0, 0}));  // 狭すぎる軸は真ん中 (1)
    CHECK(Near(easy::StayInside({0, 0}, {3, 3}, lo, hi, 0), Vec2{3, 3}));          // dt 0: 変えない
}

RM_TEST(Easy2D_CameraDeadZoneBoundsLead) {
    // 遊び (幅 2・高さ 4): 中なら動かない、出た分だけ寄る。
    CHECK(Near(easy::FollowDeadZone({0, 0}, {0.9f, -1.5f}, {2, 4}), Vec2{0, 0}));
    CHECK(Near(easy::FollowDeadZone({0, 0}, {3, -5}, {2, 4}), Vec2{2, -3}));
    CHECK(Near(easy::FollowDeadZone({0, 0}, {3, -5}, {0, 0}), Vec2{3, -5}));
    // 動ける範囲: 見える範囲 (半分 8 x 4.5) が [-10, 30] x [-2, 20] から出ない。
    CHECK(Near(easy::ConfineCenter({-5, 0}, {8, 4.5f}, {-10, -2}, {30, 20}), Vec2{-2, 2.5f}));
    CHECK(Near(easy::ConfineCenter({40, 30}, {8, 4.5f}, {-10, -2}, {30, 20}), Vec2{22, 15.5f}));
    CHECK(Near(easy::ConfineCenter({5, 5}, {8, 4.5f}, {-10, -2}, {30, 20}), Vec2{5, 5}));
    CHECK(Near(easy::ConfineCenter({5, 5}, {8, 4.5f}, {0, 0}, {10, 4}), Vec2{5, 2}));  // 範囲が狭い: 真ん中
    CHECK(Near(easy::ConfineCenter({5, 5}, {8, 4.5f}, {30, 20}, {-10, -2}), Vec2{5, 5}));  // 左下と右上が逆でも
    // 先読み: 速く動いた向き。遅い・止まった: そのまま。
    CHECK(easy::LeadSign(1, -0.1f, kStep, 0.5f) == -1);
    CHECK(easy::LeadSign(-1, 0.001f, kStep, 0.5f) == -1);
    CHECK(easy::LeadSign(0, 0, 0, 0.5f) == 0);
}

// --- 物理のスクリプト API 版 6 (キャラクターの大きさ・縦の速さ) -------------------------------------------------------
RM_TEST(Easy2D_PhysicsApi6) {
    RuntimeRegistry registry;
    registry.BeginPlugin(physics::kPluginId.Id());
    physics::RegisterRuntime(registry);
    registry.EndPlugin();
    const auto parts = ScriptApiParts(registry);
    const auto* v4 = static_cast<const RmPhysicsApi4*>(FindScriptApiPart(parts, RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION4));
    const auto* api = static_cast<const RmPhysicsApi6*>(FindScriptApiPart(parts, RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION6));
    CHECK(v4 != nullptr && api != nullptr);
    if (!v4 || !api) return;
    CHECK(api->v5.v4.dropThrough == v4->dropThrough && api->v5.v4.v3.v2.characterLaunch == v4->v3.v2.characterLaunch);

    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<physics::Character>(), &reflect::TypeOf<physics::Collider2D>()});
    const int hero = s.Create("hero");
    s.AddComponent(hero, reflect::TypeOf<space2d::Transform2D>());
    s.AddComponent(hero, reflect::TypeOf<physics::Character>());
    auto& c = *static_cast<physics::Character*>(s.Find(hero)->FindComponent(reflect::TypeOf<physics::Character>().name)->value.Get());
    c.radius = 0.4f;
    c.height = 0.5f;  // (半径の 2 倍より低い: 体は 0.81 になる)
    auto& t = *static_cast<space2d::Transform2D*>(s.Find(hero)->FindComponent(reflect::TypeOf<space2d::Transform2D>().name)->value.Get());
    t.position = {0, 5};
    const int nothing = s.Create("nothing");
    ScriptWorld sw;
    sw.scene = &s;
    float size[2] = {9, 9};
    CHECK(api->characterSize(&sw, static_cast<uint64_t>(hero), size) == 1 && Near(size[0], 0.4f) && Near(size[1], 0.81f));
    CHECK(api->characterSize(&sw, static_cast<uint64_t>(nothing), size) == 0 && size[0] == 0 && size[1] == 0);
    // 下向きの速さを入れる: 次のステップはその速さ (重力の分は足さない)。
    physics::PhysicsWorld& w = physics::WorldOf(s);
    w.Step(s, kStep, kGravity, nullptr, nullptr);
    CHECK(api->characterSetVerticalSpeed(&sw, static_cast<uint64_t>(hero), -3) == 1);
    const float before = t.position.y;
    w.Step(s, kStep, kGravity, nullptr, nullptr);
    CHECK(Near(w.Velocity(s, hero)->y, -3, 1e-3f) && Near(t.position.y, before - 3 * kStep, 2e-3f));
    // 1 回だけ: その次は重力で速くなる。
    w.Step(s, kStep, kGravity, nullptr, nullptr);
    CHECK(Near(w.Velocity(s, hero)->y, -3 - 9.81f * kStep, 1e-3f));
    CHECK(api->characterSetVerticalSpeed(&sw, static_cast<uint64_t>(nothing), -3) == 0);
    CHECK(api->characterSetVerticalSpeed(&sw, static_cast<uint64_t>(hero), std::nanf("")) == 0);
}

// --- カメラ (2D) のスクリプト API: 見える大きさと、今のゲーム画面で見える範囲 ------------------------------------------
RM_TEST(Easy2D_Camera2DScriptApi) {
    RuntimeRegistry registry;
    registry.BeginPlugin(game_x_2d::kPluginId.Id());
    game_x_2d::RegisterRuntime(registry);
    registry.EndPlugin();
    const auto parts = ScriptApiParts(registry);
    const auto* api = static_cast<const RmCamera2DApi*>(FindScriptApiPart(parts, RM_PART_CAMERA2D, RM_PART_CAMERA2D_VERSION));
    CHECK(api != nullptr);
    if (!api) return;
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_2d::Camera2D>()});
    const int cam = s.Create("cam");
    s.AddComponent(cam, reflect::TypeOf<game_x_2d::Camera2D>());
    const int other = s.Create("other");
    ScriptWorld sw;
    sw.scene = &s;
    sw.screen = {1600, 900};
    const auto id = static_cast<uint64_t>(cam);
    CHECK(api->has(&sw, id) == 1 && api->has(&sw, static_cast<uint64_t>(other)) == 0 && api->has(&sw, 0) == 0);
    CHECK(Near(api->size(&sw, id), 5));
    float half[2] = {0, 0};
    CHECK(api->halfExtent(&sw, id, half) == 1 && Near(half[0], 5 * 16.0f / 9.0f) && Near(half[1], 5));
    api->setSize(&sw, id, 2);
    sw.screen = {800, 800};  // (正方形の画面)
    CHECK(api->halfExtent(&sw, id, half) == 1 && Near(half[0], 2) && Near(half[1], 2));
    api->setSize(&sw, id, -1);  // (欄と同じ下限)
    CHECK(api->size(&sw, id) > 0);
    CHECK(api->halfExtent(&sw, static_cast<uint64_t>(other), half) == 0 && half[0] == 0);
}

// --- テンプレートのスクリプト ---------------------------------------------------------------------------------------
RM_TEST(Easy2D_BuiltinTemplateScripts) {
    RuntimeRegistry reg;
    reg.BeginPlugin(easy_controls_x_2d::kPluginId.Id());
    easy_controls_x_2d::RegisterRuntime(reg);
    reg.EndPlugin();
    const std::vector<BuiltinScripts> builtins = BuiltinScriptsOf(reg);
    CHECK(builtins.size() == 1 && builtins[0].plugin == easy_controls_x_2d::kPluginId.Id());
    ScriptWorld w;
    const RmApi api = MakeScriptApi(w);
    ScriptModule m;
    CHECK(m.SetBuiltins(builtins, api).empty());
    struct Want {
        const char* type;
        const char* label;
        const char* field;
    };
    for (const Want& want : {Want{"rm::easy_controls::EasyMoveSide", "簡易移動 (2D 横から)", "wallJump"}, Want{"rm::easy_controls::EasyMoveTop", "簡易移動 (2D 上から)", "slowMarker"},
                             Want{"rm::easy_controls::EasyCamera2D", "簡易カメラ (2D)", "boundsMax"}}) {
        const ScriptType* t = m.Find(want.type);
        CHECK(t != nullptr && m.BuiltinOf(want.type) != nullptr);
        if (!t) continue;
        CHECK(std::string_view(t->desc.label) == want.label);
        CHECK(std::any_of(t->fields.begin(), t->fields.end(), [&](const reflect::FieldDesc& f) { return std::string_view(f.name) == want.field; }));
    }
    // 同じ計算は 1 か所 (RMEasy.h)・位置は書かない (横から: 動かすのはいつも物理のキャラクター)・3D を知らない。
    const std::string side = ReadScript("EasyMoveSide.cpp"), top = ReadScript("EasyMoveTop.cpp"), cam = ReadScript("EasyCamera2D.cpp");
    CHECK(!side.empty() && !top.empty() && !cam.empty());
    CHECK(side.find("rm::easy::StepJump") != std::string::npos && side.find("rm::easy::CutJump") != std::string::npos && side.find("rm::easy::Accelerate") != std::string::npos);
    CHECK(side.find("SetPosition") == std::string::npos && side.find("SetWorldPosition") == std::string::npos);
    CHECK(top.find("rm::easy::TopDownDirection") != std::string::npos && top.find("rm::easy::StayInside") != std::string::npos);
    CHECK(cam.find("rm::easy::FollowDeadZone") != std::string::npos && cam.find("rm::easy::ConfineCenter") != std::string::npos);
    for (const std::string* text : {&side, &top, &cam}) CHECK(text->find("RM3D.h") == std::string::npos);
}

// 横から: 地面に立つ・歩く (左右反転)・押し続けたジャンプと早く離したジャンプの高さ。
RM_TEST(Easy2D_SideWalksAndJumps) {
    Play2D p(SideScene(R"({"walkSpeed": 4, "jumpHeight": 3, "minJumpHeight": 0.8})"));
    p.Frames(60);
    CHECK(p.Logged("簡易移動 (2D 横から): 「プレイヤー」が地面に立ちました"));
    CHECK(Near(p.At(1).y, 0, 0.05f));
    // 左へ 1 秒: 4 m/s (速くなるまで 0.1 秒) で、絵は裏返る。
    p.input.keys[VK_LEFT] = 1;
    p.Frames(60);
    p.input.keys[VK_LEFT] = 0;
    CHECK(p.At(1).x < -3.4f && p.At(1).x > -4.2f);
    CHECK(p.T(1).scale.x < 0);
    p.Frames(30);  // 止まる
    // 押し続けたジャンプ: 3 m。
    const float floor = p.At(1).y;
    p.input.keys[VK_SPACE] = 1;
    float top = floor;
    for (int i = 0; i < 90; ++i) {
        p.Frames(1);
        top = std::max(top, p.At(1).y);
    }
    p.input.keys[VK_SPACE] = 0;
    CHECK(Near(top - floor, 3, 0.25f));
    p.Frames(60);
    // すぐ離したジャンプ: 早く離したときの高さ (0.8 m) あたり。
    p.Tap(VK_SPACE);
    top = floor;
    for (int i = 0; i < 90; ++i) {
        p.Frames(1);
        top = std::max(top, p.At(1).y);
    }
    CHECK(top - floor > 0.6f && top - floor < 1.3f);
}

// 横から: 壁ジャンプ (オン) と壁で滑り落ちる。オフなら壁では跳ばない。
RM_TEST(Easy2D_SideWallJumpAndSlide) {
    for (const bool on : {true, false}) {
        // (押す長さで高さを変えない: すぐ離しても 3 m 跳び、壁で滑る間に地面まで落ちない)
        Play2D p(SideScene(on ? R"({"wallJump": true, "wallSlideSpeed": 1.5, "airJumps": 0, "variableJump": false})"
                              : R"({"wallJump": false, "airJumps": 0, "variableJump": false})"));
        p.Frames(30);
        // 右へ走って跳び、壁 (x 3) に張り付く。
        p.input.keys[VK_RIGHT] = 1;
        p.Frames(20);
        p.Tap(VK_SPACE);
        p.input.keys[VK_RIGHT] = 1;
        p.Frames(50);  // 上りきって落ち始める
        CHECK(p.At(1).x > 2.5f && p.At(1).y > 0.5f);
        // 壁に押し付けて落ちる間: 滑る速さより速く落ちない (オフなら重力のまま)。
        float fastest = 0;
        for (int i = 0; i < 30; ++i) {
            p.Frames(1);
            fastest = std::min(fastest, p.Vy(1));
        }
        CHECK(on ? fastest >= -1.5f - 0.2f : fastest < -3);
        // 壁ジャンプ: 壁と反対 (左) へ跳ぶ (右は離して)。
        p.input.keys[VK_RIGHT] = 0;
        const Vec2 before = p.At(1);
        p.Tap(VK_SPACE);
        p.Frames(18);
        const Vec2 after = p.At(1);
        if (on) {
            CHECK(after.x < before.x - 0.6f && after.y > before.y + 0.3f);
            CHECK(p.T(1).scale.x < 0);  // (左へ跳んだ: 左を向く)
        } else {
            CHECK(after.x > before.x - 0.2f && after.y < before.y);
        }
    }
}

// 上から: 剛体で動いて壁で止まる・4 方向・低速の印・画面の中に留める (剛体の無い物は Transform 2D)。
RM_TEST(Easy2D_TopDownMoves) {
    Play2D p(R"(
      {"id": 1, "parent": 0, "name": "カメラ", "active": true, "components": [
        {"type": "rm::space2d::Transform2D", "data": {"position": [0, 0]}},
        {"type": "rm::game_x_2d::Camera2D", "data": {"size": 3}}]},
      {"id": 2, "parent": 0, "name": "プレイヤー", "active": true, "components": [
        {"type": "rm::space2d::Transform2D", "data": {"position": [0, 0]}},
        {"type": "rm::physics::Collider2D", "data": {"shape": "Circle", "radius": 0.4}},
        {"type": "rm::physics::Rigidbody", "data": {"friction": 0, "gravityScale": 0, "lockRotationZ": true}},
        {"type": "rm::easy_controls::EasyMoveTop", "data": {"moveSpeed": 4, "directions": "Four", "slowMode": true, "slowSpeed": 1, "slowMarker": 3}}]},
      {"id": 3, "parent": 2, "name": "印", "active": true, "components": [
        {"type": "rm::space2d::Transform2D", "data": {"position": [0, 0]}}]},
      {"id": 4, "parent": 0, "name": "壁", "active": true, "components": [
        {"type": "rm::space2d::Transform2D", "data": {"position": [0, 3], "scale": [10, 1]}},
        {"type": "rm::physics::Collider2D", "data": {}}]},
      {"id": 5, "parent": 0, "name": "弾をよける機体", "active": true, "components": [
        {"type": "rm::space2d::Transform2D", "data": {"position": [-20, 0]}},
        {"type": "rm::easy_controls::EasyMoveTop", "data": {"moveSpeed": 10, "keepOnScreen": true, "screenMargin": 0.5, "facing": "None"}}]})");
    p.world.camera = 1;
    p.Frames(2);
    CHECK(p.Logged("「プレイヤー」を剛体の速さで動かします") && p.Logged("「弾をよける機体」を Transform 2D で動かします"));
    CHECK(!p.scene.Find(3)->data.active);  // (低速の間だけ見せる)
    // 右上へ倒す (4 方向: 強い右だけ)。重力は 0: 下へ落ちない。
    p.input.keys[VK_RIGHT] = 1;
    p.Frames(30);
    CHECK(p.At(2).x > 1.5f && Near(p.At(2).y, 0, 0.05f));
    p.input.keys[VK_RIGHT] = 0;
    // 上へ: 壁 (下の面 y 2.5) で止まる。
    p.input.keys[VK_UP] = 1;
    p.Frames(90);
    p.input.keys[VK_UP] = 0;
    CHECK(Near(p.At(2).y, 2.1f, 0.06f));
    // 低速 (Shift): 印が出て、ゆっくり (1 m/s)。
    p.input.keys[VK_SHIFT] = 1;
    p.input.keys[VK_DOWN] = 1;
    p.Frames(30);
    CHECK(p.scene.Find(3)->data.active);
    const float y0 = p.At(2).y;
    p.Frames(60);
    CHECK(Near(y0 - p.At(2).y, 1, 0.1f));
    p.input.keys[VK_SHIFT] = 0;
    p.input.keys[VK_DOWN] = 0;
    p.Frames(2);
    CHECK(!p.scene.Find(3)->data.active);
    // 画面の中に留める (カメラ (0, 0)・見える大きさ 3・1600 x 900): 外にいた機体は中へ、端から 0.5 の所で止まる。
    p.input.keys[VK_LEFT] = 1;
    p.Frames(60);
    p.input.keys[VK_LEFT] = 0;
    CHECK(Near(p.At(5).x, -3 * 16.0f / 9.0f + 0.5f, 0.01f) && std::fabs(p.At(5).y) <= 3 - 0.5f + 0.01f);
}

// カメラ (2D): 追う物の子から外れて追う・遊び・動ける範囲で止まる・縦に追わない。
RM_TEST(Easy2D_CameraFollowsInsideBounds) {
    Play2D p(R"(
      {"id": 1, "parent": 0, "name": "プレイヤー", "active": true, "components": [
        {"type": "rm::space2d::Transform2D", "data": {"position": [0, 0]}},
        {"type": "rm::easy_controls::EasyMoveTop", "data": {"moveSpeed": 6, "accelTime": 0, "decelTime": 0}}]},
      {"id": 2, "parent": 1, "name": "カメラ", "active": true, "components": [
        {"type": "rm::space2d::Transform2D", "data": {"position": [0, 0]}},
        {"type": "rm::game_x_2d::Camera2D", "data": {"size": 2}},
        {"type": "rm::easy_controls::EasyCamera2D", "data": {"offset": [0, 0], "deadZone": [1, 1], "lookAhead": [0, 0], "smoothing": 0,
                                                             "followY": false, "useBounds": true, "boundsMin": [-10, -10], "boundsMax": [10, 10]}}]})");
    p.Frames(2);
    CHECK(p.Logged("簡易カメラ (2D): 「プレイヤー」を追います"));
    CHECK(p.scene.Find(2)->data.parent == 0);  // (追う間は親から外れる)
    // 右へ: 遊び (半分 0.5) だけ遅れて追う。縦は追わない。
    p.input.keys[VK_RIGHT] = 1;
    p.input.keys[VK_UP] = 1;
    p.Frames(30);
    p.input.keys[VK_UP] = 0;
    CHECK(Near(p.At(2).x, p.At(1).x - 0.5f, 0.12f) && Near(p.At(2).y, 0, 1e-4f) && p.At(1).y > 1);  // (1 フレームの遅れまで: スクリプトの順)
    // 範囲の右の端: 見える範囲の半分 (2 x 16/9) の内側で止まる。
    p.Frames(240);
    p.input.keys[VK_RIGHT] = 0;
    CHECK(p.At(1).x > 20 && Near(p.At(2).x, 10 - 2 * 16.0f / 9.0f, 0.01f));
}
