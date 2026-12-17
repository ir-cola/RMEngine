// 重力の場 G2 (docs/GRAVITY.md 3-c) のテスト: 簡易操作の 3D の計算 (sdk/RMEasy.h: 上が傾いたときの向き・遅れて追う・遅れて回る上)
// と、Play と同じ道 (スクリプトのフレーム → 物理の固定ステップ) でキャラクターが球の星を一周歩く・簡易カメラが上を合わせる。

#include "Test.h"

#include "base/Json.h"
#include "core/RuntimeRegistry.h"
#include "core/reflect/Data.h"
#include "platform/Win.h"
#include "rm_engine/easy_controls_x_3d/runtime/Id.h"
#include "rm_engine/easy_controls_x_3d/runtime/Register.h"
#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/Id.h"
#include "rm_engine/game_x_3d/runtime/Register.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/physics/runtime/Register.h"
#include "rm_engine/space3d/runtime/Transform.h"
// (エンジンのヘッダーの後に: TestScriptMath.cpp と同じ)
#include "rm_engine/game_production/runtime/sdk/RMMath.h"
#include "rm_engine/easy_controls/runtime/sdk/RMEasy.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_production;

namespace {

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }
bool Near(rm::Vec3 a, rm::Vec3 b, float eps = 1e-4f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps); }

constexpr float kStep = 1.0f / 60.0f;
const rm::Vec3 kGravity{0, -9.81f, 0};

// 3D のゲームを 1 つ、Play のように動かす: 物理・ゲーム制作 × 3D・簡易操作 × 3D の口、テンプレートのスクリプト、標準の入力。
struct Play3D {
    RuntimeRegistry registry;
    ScriptModule module;
    ScriptWorld world;
    RmApi api{};
    Scene scene;
    ScriptRunner runner;
    std::vector<InputAction> actions = DefaultInputActions();
    InputFrame input;
    std::vector<std::string> logs;

    explicit Play3D(const std::string& entities) {
        registry.BeginPlugin(physics::kPluginId.Id());
        physics::RegisterRuntime(registry);
        registry.EndPlugin();
        registry.BeginPlugin(game_x_3d::kPluginId.Id());
        game_x_3d::RegisterRuntime(registry);
        registry.EndPlugin();
        registry.BeginPlugin(easy_controls_x_3d::kPluginId.Id());
        easy_controls_x_3d::RegisterRuntime(registry);
        registry.EndPlugin();
        world.parts = ScriptApiParts(registry);
        world.registry = &registry;
        world.actions = &actions;
        world.screen = {1600, 900};
        world.readInput = [this] { return input; };
        world.log = [this](int, std::string_view text) { logs.emplace_back(text); };
        api = MakeScriptApi(world);
        CHECK(module.SetBuiltins(BuiltinScriptsOf(registry), api).empty());
        std::vector<const reflect::TypeDesc*> types{&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Camera>(),
                                                    &reflect::TypeOf<physics::Collider>(), &reflect::TypeOf<physics::Rigidbody>(),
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
    Play3D(const Play3D&) = delete;

    void Frames(int n) {
        for (int i = 0; i < n; ++i) {
            runner.Frame(scene, world, module, {}, kStep);  // (入力はここで読む)
            physics::WorldOf(scene).Step(scene, kStep, kGravity, nullptr, nullptr, &registry);
        }
    }
    space3d::Transform& T(int id) {
        return *static_cast<space3d::Transform*>(scene.Find(id)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get());
    }
    rm::Vec3 At(int id) {
        const Vec3 p = T(id).position;
        return {p.x, p.y, p.z};
    }
    // ワールドの回転の上と前 (親の無い物: Transform の回転)。
    rm::Vec3 Axis(int id, int column) {
        const space3d::Mat4 m = space3d::RotationMatrix(T(id).rotation);
        return {m.m[column][0], m.m[column][1], m.m[column][2]};
    }
    bool Logged(std::string_view part) const {
        return std::any_of(logs.begin(), logs.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; });
    }
};

// 半径 5 の球の星 (中心が原点。重力の場: 点・範囲 30 m) と、その上に立つプレイヤー。`more`: ほかの物。
std::string PlanetScene(const std::string& more = "") {
    return R"(
      {"id": 1, "parent": 0, "name": "星", "active": true, "components": [
        {"type": "rm::space3d::Transform", "data": {}},
        {"type": "rm::physics::Collider", "data": {"shape": "Sphere", "radius": 5}},
        {"type": "rm::physics::GravityField", "data": {"shape": "Point", "radius": 30}}]},
      {"id": 2, "parent": 0, "name": "プレイヤー", "active": true, "components": [
        {"type": "rm::space3d::Transform", "data": {"position": [0, 5.05, 0]}},
        {"type": "rm::physics::Character", "data": {}},
        {"type": "rm::easy_controls::EasyMove", "data": {"walkSpeed": 4}}]})" + more;
}

float Len(rm::Vec3 v) { return rm::Length(v); }

}  // namespace

// --- 純粋な計算 ---------------------------------------------------------------------------------------------------

// 上が (0, 1, 0) なら 2D の式と同じ。傾いた上では面の中の向き。
RM_TEST(Gravity_EasyPlaneDirections) {
    for (const float yaw : {0.f, 30.f, -120.f}) {
        const rm::Vec2 flat = rm::easy::CameraRelative(0.5f, 1, yaw);
        const rm::Vec3 forward{std::sin(yaw * Math::Deg2Rad), 0, std::cos(yaw * Math::Deg2Rad)};
        const rm::Vec3 on = rm::easy::PlaneRelative(0.5f, 1, forward, {0, 1, 0});
        CHECK(Near(on, {flat.x, 0, flat.y}));
        for (const float pitch : {0.f, 25.f, -40.f}) CHECK(Near(rm::easy::ForwardOnUp({0, 0, 1}, {0, 1, 0}, yaw, pitch), rm::easy::Forward(yaw, pitch)));
    }
    // 横を向いた上 (+X): 前 (0, 0, 1) の右は (0, -1, 0)。
    CHECK(Near(rm::easy::PlaneRelative(1, 0, {0, 0, 1}, {1, 0, 0}), {0, -1, 0}));
    CHECK(Near(rm::easy::TangentForward({1, 1, 0}, {1, 0, 0}, {0, 0, 1}), {0, 1, 0}));
    CHECK(Near(rm::easy::TangentForward({1, 0, 0}, {1, 0, 0}, {0, 0, 1}), {0, 0, 1}));  // (潰れた: 代わりの向き)
    CHECK(Near(rm::easy::OnPlane({3, 4, 0}, {0, 1, 0}), {5, 0, 0}));
    // 上が +Y から +X へ回ると、前 (0, 0, 1) はそのまま (回る軸が Z)、上の向き (0, 1, 0) は (1, 0, 0) へ。
    CHECK(Near(rm::easy::CarryAlong({0, 0, 1}, {0, 1, 0}, {1, 0, 0}), {0, 0, 1}));
    CHECK(Near(rm::easy::CarryAlong({0, 1, 0}, {0, 1, 0}, {1, 0, 0}), {1, 0, 0}));
    // 前を回す: 1 回に最大の角度まで。
    const rm::Vec3 turned = rm::easy::TurnTowardsOnPlane({0, 0, 1}, {1, 0, 0}, {0, 1, 0}, 30);
    CHECK(Near(turned, {0.5f, 0, std::sqrt(3.f) / 2}, 1e-3f));
    CHECK(Near(rm::easy::TurnTowardsOnPlane({0, 0, 1}, {1, 0, 0}, {0, 1, 0}, 180), {1, 0, 0}, 1e-3f));
    // 3D の Accelerate は 2D と同じ。
    const rm::Vec2 a2 = rm::easy::Accelerate(rm::Vec2{1, 0}, rm::Vec2{0, 4}, 4, 0.1f, 0.08f, 1, kStep);
    const rm::Vec3 a3 = rm::easy::Accelerate3D(rm::Vec3{1, 0, 0}, rm::Vec3{0, 0, 4}, 4, 0.1f, 0.08f, 1, kStep);
    CHECK(Near(a3, {a2.x, 0, a2.y}));
}

// 遅れて追う点は「離れてよい距離」より離れない。止まると遅れの時間で追いつく。
RM_TEST(Gravity_EasyFollowWithin) {
    rm::Vec3 pivot{0, 0, 0}, target{0, 0, 0};
    float worst = 0;
    for (int i = 0; i < 120; ++i) {  // 秒速 60 m で走る (遅れ 0.3 秒なら 18 m 離れるはず)
        target.x += 60 * kStep;
        pivot = rm::easy::FollowWithin(pivot, target, kStep, 0.3f, 2);
        worst = std::max(worst, Len(target - pivot));
    }
    CHECK(worst <= 2 + 1e-4f && worst > 1.9f);
    for (int i = 0; i < 180; ++i) pivot = rm::easy::FollowWithin(pivot, target, kStep, 0.3f, 2);  // 止まって 3 秒
    CHECK(Len(target - pivot) < 0.01f);
    // 上限なし (0): ふつうの遅れ。
    rm::Vec3 free{0, 0, 0};
    free = rm::easy::FollowWithin(free, {100, 0, 0}, kStep, 0.3f, 0);
    CHECK(Near(free.x, 100 * rm::easy::SmoothFactor(kStep, 0.3f), 1e-3f));
}

// 遅れて回る上は「ずれてよい角度」よりずれない。時間をかけて合わせる。反対向きでも回れる。
RM_TEST(Gravity_EasyTurnUpWithin) {
    rm::Vec3 up{0, 1, 0};
    up = rm::easy::TurnUpWithin(up, {1, 0, 0}, kStep, 0.5f, 45);
    CHECK(rm::Angle(up, {1, 0, 0}) <= 45 + 1e-3f && Near(Len(up), 1));
    for (int i = 0; i < 300; ++i) up = rm::easy::TurnUpWithin(up, {1, 0, 0}, kStep, 0.5f, 45);
    CHECK(Near(up, {1, 0, 0}, 1e-3f));
    rm::Vec3 flip{0, 1, 0};
    flip = rm::easy::TurnUpWithin(flip, {0, -1, 0}, kStep, 0.5f, 45);
    CHECK(rm::Angle(flip, {0, -1, 0}) <= 45 + 1e-3f && Near(Len(flip), 1));
    // 上限なし (0): 1 フレームでは少しだけ。
    rm::Vec3 slow{0, 1, 0};
    slow = rm::easy::TurnUpWithin(slow, {1, 0, 0}, kStep, 0.5f, 0);
    CHECK(rm::Angle(slow, {0, 1, 0}) < 5);
}

// --- Play と同じ道 ---------------------------------------------------------------------------------------------------

// 球の星を一周歩く: 前を押し続けると、星の下を通って上に戻る。足は星の表面から離れず、体の上は外を向く。
RM_TEST(Gravity_WalkAroundPlanet) {
    Play3D p(PlanetScene());
    p.Frames(60);
    CHECK(p.Logged("簡易移動: 「プレイヤー」が地面に立ちました"));
    CHECK(Near(Len(p.At(2)), 5, 0.05f));
    p.input.keys[static_cast<size_t>(VK_UP)] = 1;
    bool bottom = false, back = false;
    float lo = 100, hi = 0;
    for (int i = 0; i < 60 * 12 && !back; ++i) {
        p.Frames(1);
        const rm::Vec3 at = p.At(2);
        lo = std::min(lo, Len(at)), hi = std::max(hi, Len(at));
        if (at.y < -4.8f) bottom = true;
        if (bottom && at.y > 4.8f) back = true;
    }
    p.input.keys[static_cast<size_t>(VK_UP)] = 0;
    CHECK(bottom && back);
    CHECK(lo > 4.9f && hi < 5.2f);
    // 体の上 (Transform の Y) と物理の上は、星の外を向く。
    const rm::Vec3 out = rm::Normalize(p.At(2));
    CHECK(rm::Dot(p.Axis(2, 1), out) > 0.98f);
    const rm::Vec3 up = [&] {
        const auto u = physics::WorldOf(p.scene).CharacterUp(2);
        return u ? rm::Vec3{u->x, u->y, u->z} : rm::Vec3{0, 0, 0};
    }();
    CHECK(rm::Dot(up, out) > 0.98f);
    p.Frames(30);
    CHECK(physics::WorldOf(p.scene).Grounded(2));
}

// 簡易カメラ (TPS): 星の横まで歩くと、カメラの上もプレイヤーの上に合う (ずれてよい角度の中)。見る点は離れてよい距離の中。
RM_TEST(Gravity_CameraFollowsUpOnPlanet) {
    Play3D p(PlanetScene(R"(,
      {"id": 3, "parent": 0, "name": "カメラ", "active": true, "components": [
        {"type": "rm::space3d::Transform", "data": {"position": [0, 7, -4]}},
        {"type": "rm::game_x_3d::Camera", "data": {}},
        {"type": "rm::easy_controls::EasyCamera", "data": {"kind": "ThirdPerson", "target": 2, "lockCursor": false, "avoidWalls": false,
                                                        "upTime": 0.3, "maxUpAngle": 45, "maxLag": 2}}]})"));
    p.Frames(60);
    p.input.keys[static_cast<size_t>(VK_UP)] = 1;
    float worstUp = 0;
    for (int i = 0; i < 150; ++i) {  // 4 m/s で 2.5 秒: 星の上から横の近くへ (約 115 度)
        p.Frames(1);
        const rm::Vec3 out = rm::Normalize(p.At(2));
        worstUp = std::max(worstUp, rm::Angle(p.Axis(3, 1), out));
    }
    p.input.keys[static_cast<size_t>(VK_UP)] = 0;
    CHECK(worstUp <= 45 + 0.5f);
    p.Frames(90);  // 止まって 1.5 秒: 追いつく
    const rm::Vec3 out = rm::Normalize(p.At(2));
    CHECK(rm::Angle(p.Axis(3, 1), out) < 2);
    // カメラは見る点 (足元 + 上 × 高さ) の後ろ、距離 4 の所。
    const rm::Vec3 eye = p.At(2) + out * 1.6f;
    CHECK(Near(Len(p.At(3) - eye), 4, 0.1f));
    // 星から離れる (場の外): 世界の上に戻る。
    p.T(2).position = {0, 100, 0};
    p.Frames(120);
    CHECK(rm::Angle(p.Axis(3, 1), {0, 1, 0}) < 2);
}

// 剛体の「体の上を重力に合わせる」: 横に倒して星の横に置いた箱が、落ちて起き上がり、体の上が星の外を向く。切った箱は倒れたまま。
RM_TEST(Gravity_RigidbodyAlignsUp) {
    Play3D p(PlanetScene(R"(,
      {"id": 3, "parent": 0, "name": "起き上がる箱", "active": true, "components": [
        {"type": "rm::space3d::Transform", "data": {"position": [6.5, 0, 0], "rotation": [80, 0, 0]}},
        {"type": "rm::physics::Collider", "data": {"shape": "Box"}},
        {"type": "rm::physics::Rigidbody", "data": {"alignToGravity": true, "alignSpeed": 180}}]},
      {"id": 4, "parent": 0, "name": "そのままの箱", "active": true, "components": [
        {"type": "rm::space3d::Transform", "data": {"position": [-6.5, 0, 0], "rotation": [80, 0, 0]}},
        {"type": "rm::physics::Collider", "data": {"shape": "Box"}},
        {"type": "rm::physics::Rigidbody", "data": {}}]})"));
    p.Frames(240);
    CHECK(Near(Len(p.At(3)), 5.5f, 0.1f));
    CHECK(rm::Dot(p.Axis(3, 1), rm::Normalize(p.At(3))) > 0.98f);
    CHECK(Near(Len(p.At(4)), 5.5f, 0.1f));
    CHECK(std::fabs(rm::Dot(p.Axis(4, 1), rm::Normalize(p.At(4)))) < 0.5f);  // (横に倒れたまま)
}
