// 重力の場 G4b (docs/GRAVITY.md) のテスト: 簡易操作 × 2D を 2D の重力の場で。簡易カメラ (2D) の遅れて回る角度 (RMEasy.h - 純粋) と、
// Play と同じ道 (スクリプトのフレーム → 物理の固定ステップ) で、簡易移動 (2D 横から) が円の星を一周する・簡易カメラ (2D) が回る。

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

constexpr float kStep = 1.0f / 60.0f;
const Vec3 kGravity{0, -9.81f, 0};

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
                                                    &reflect::TypeOf<physics::Character>(), &reflect::TypeOf<physics::GravityField>()};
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

// 半径 5 の円の星 (中心が原点。重力の場: 点・範囲 20 m) と、その上に立つプレイヤー。`more`: ほかの物。
std::string Planet2DScene(const std::string& more = "") {
    return R"(
      {"id": 1, "parent": 0, "name": "星", "active": true, "components": [
        {"type": "rm::space2d::Transform2D", "data": {}},
        {"type": "rm::physics::Collider2D", "data": {"shape": "Circle", "radius": 5}},
        {"type": "rm::physics::GravityField", "data": {"shape": "Point", "radius": 20}}]},
      {"id": 2, "parent": 0, "name": "プレイヤー", "active": true, "components": [
        {"type": "rm::space2d::Transform2D", "data": {"position": [0, 5.05]}},
        {"type": "rm::physics::Character", "data": {"radius": 0.35, "height": 1.0}},
        {"type": "rm::easy_controls::EasyMoveSide", "data": {"walkSpeed": 4}}]})" + more;
}

float Len(Vec2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }

// 角度 `degrees` の物の上 (0, 1) を回した向き。
Vec2 UpOf(float degrees) {
    const float r = degrees * 3.14159265f / 180;
    return {-std::sin(r), std::cos(r)};
}

float AngleBetween(Vec2 a, Vec2 b) {
    const float c = std::clamp((a.x * b.x + a.y * b.y) / std::max(Len(a) * Len(b), 1e-12f), -1.f, 1.f);
    return std::acos(c) * 180 / 3.14159265f;
}

}  // namespace

// 遅れて回る角度: 近い回り方で、ずれてよい角度より離れない。時間で追いつく。上限なし (0) は 1 フレームで少しだけ。
RM_TEST(Gravity_EasyTurnAngleWithin) {
    float a = 0;
    a = rm::easy::TurnAngleWithin(a, 90, kStep, 0.5f, 45);
    CHECK(Near(a, 45, 1e-3f));
    for (int i = 0; i < 300; ++i) a = rm::easy::TurnAngleWithin(a, 90, kStep, 0.5f, 45);
    CHECK(Near(a, 90, 0.01f));
    // 170 -> -170: 近い方 (+20 度) へ回る。
    const float wrap = rm::easy::TurnAngleWithin(170, -170, kStep, 0.5f, 0);
    CHECK(rm::Math::DeltaAngle(170, wrap) > 0 && rm::Math::DeltaAngle(170, wrap) < 2);
    CHECK(Near(rm::easy::TurnAngleWithin(10, 30, kStep, 0, 45), 30));  // (時間 0: すぐ)
}

// 簡易移動 (2D 横から) で円の星を一周: 右を押し続けると星の下を通って上に戻る。足は面から離れず、絵 (Transform 2D) は外を向く。
// 星の横で跳ぶと、外へ跳んで同じ所へ戻る。
RM_TEST(Gravity_WalkAroundPlanet2D) {
    Play2D p(Planet2DScene());
    p.Frames(60);
    CHECK(p.Logged("簡易移動 (2D 横から): 「プレイヤー」が地面に立ちました"));
    p.input.keys[VK_RIGHT] = 1;
    bool bottom = false, back = false;
    float lo = 100, hi = 0;
    for (int i = 0; i < 60 * 15 && !back; ++i) {
        p.Frames(1);
        const Vec2 at = p.At(2);
        lo = std::min(lo, Len(at)), hi = std::max(hi, Len(at));
        if (at.y < -4.8f) bottom = true;
        if (bottom && at.y > 4.8f) back = true;
    }
    CHECK(bottom && back);
    CHECK(lo > 4.9f && hi < 5.3f);
    // 右の横 (x > 4.9) まで歩いて止まる。
    for (int i = 0; i < 60 * 8 && p.At(2).x < 4.9f; ++i) p.Frames(1);
    p.input.keys[VK_RIGHT] = 0;
    p.Frames(40);
    const Vec2 out{p.At(2).x / Len(p.At(2)), p.At(2).y / Len(p.At(2))};
    CHECK(out.x > 0.9f);
    CHECK(AngleBetween(UpOf(p.T(2).rotation), out) < 3);
    // 跳ぶ: 外へ上がって、落ちて面に戻る (星の横でも)。
    const Vec2 before = p.At(2);
    p.input.keys[VK_SPACE] = 1;
    float highest = 0;
    for (int i = 0; i < 40; ++i) {
        p.Frames(1);
        highest = std::max(highest, Len(p.At(2)));
    }
    p.input.keys[VK_SPACE] = 0;
    p.Frames(90);
    CHECK(highest > 5.8f);
    CHECK(Len(p.At(2) - before) < 0.3f);
}

// 簡易カメラ (2D): 星の横まで歩くと、カメラの回転がプレイヤーの回転に合う (ずれてよい角度の中)。場の外では 0 に戻る。
RM_TEST(Gravity_Camera2DTurnsOnPlanet) {
    Play2D p(Planet2DScene(R"(,
      {"id": 3, "parent": 0, "name": "カメラ", "active": true, "components": [
        {"type": "rm::space2d::Transform2D", "data": {"position": [0, 6]}},
        {"type": "rm::game_x_2d::Camera2D", "data": {"size": 6}},
        {"type": "rm::easy_controls::EasyCamera2D", "data": {"target": 2, "deadZone": [0, 0], "lookAhead": [0, 0], "upTime": 0.3, "maxUpAngle": 30}}]})"));
    p.Frames(60);
    CHECK(Near(p.T(3).rotation, 0, 1e-3f));  // (星の上: プレイヤーも 0 度)
    p.input.keys[VK_RIGHT] = 1;
    float worst = 0;
    for (int i = 0; i < 60 * 8 && p.At(2).x < 4.9f; ++i) {
        p.Frames(1);
        worst = std::max(worst, std::fabs(rm::Math::DeltaAngle(p.T(3).rotation, p.T(2).rotation)));
    }
    p.input.keys[VK_RIGHT] = 0;
    CHECK(worst <= 30 + 0.5f);
    p.Frames(90);  // 止まって 1.5 秒: 追いつく
    CHECK(std::fabs(rm::Math::DeltaAngle(p.T(3).rotation, p.T(2).rotation)) < 1);
    // カメラの上は星の外 (右の横の近く)。真ん中は、足元から上 (外) へずらし (0, 1) の所。
    const Vec2 out{p.At(2).x / Len(p.At(2)), p.At(2).y / Len(p.At(2))};
    CHECK(AngleBetween(UpOf(p.T(3).rotation), out) < 3 && out.x > 0.9f);
    const Vec2 want{p.At(2).x + out.x, p.At(2).y + out.y};
    CHECK(Len(p.At(3) - want) < 0.1f);
    // 星から離れる (場の外): 0 度に戻る。
    p.T(2).position = {0, 100};
    p.Frames(120);
    CHECK(std::fabs(rm::Math::DeltaAngle(p.T(3).rotation, 0)) < 1);
}
