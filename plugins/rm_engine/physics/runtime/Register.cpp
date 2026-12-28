#include "rm_engine/physics/runtime/Register.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/DebugDraw.h"
#include "rm_engine/game_production/runtime/GameSettingParts.h"
#include "rm_engine/game_production/runtime/SceneFile.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/physics/runtime/CollisionLayers.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Joint.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/physics/runtime/ScriptPhysics.h"
#include "rm_engine/physics/runtime/ShapeLines.h"

namespace rm::physics {

namespace {

// 右手系のころ (2026-11-20 より前) の値を左手系へ (Z で写す): コライダーのずらしと重力の Z。
void MirrorCollider(json::Value& data) { game_production::NegateJsonNumber(data, "offset", 2); }
void MirrorGravity(json::Value& data) { game_production::NegateJsonNumber(data, "gravity", 2); }

// Play 中と書き出したゲームの当たりの形の線 (デバッグコンソールの「lines physics on」): 全部、ゲームの色で。
void GameShapeLines(const game_production::Scene& scene, game_production::DebugDraw& out) {
    ShapeLines(scene, {}, true, kGameShapeColors, out);
    GravityFieldLines(scene, {}, true, kGameGravityColors, out);
}

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    using game_production::ComponentInfo;
    using game_production::kComponentPoint;
    static const game_production::MirrorZInfo kMirrors[] = {{"rm::physics::Collider", &MirrorCollider}, {"rm::physics::PhysicsSettings", &MirrorGravity}};
    for (const auto& m : kMirrors) registry.Contribute(game_production::kMirrorZPoint, m);
    // 部品: データだけ - ワールドが固定ステップごとに読む (手で足した)。
    static const ComponentInfo kRigidbody{.type = &reflect::TypeOf<Rigidbody>, .folder = "物理"};
    registry.Contribute(kComponentPoint, kRigidbody);
    static const ComponentInfo kCollider{.type = &reflect::TypeOf<Collider>, .folder = "物理"};
    registry.Contribute(kComponentPoint, kCollider);
    static const ComponentInfo kCollider2D{.type = &reflect::TypeOf<Collider2D>, .folder = "物理"};
    registry.Contribute(kComponentPoint, kCollider2D);
    static const ComponentInfo kCharacter{.type = &reflect::TypeOf<Character>, .folder = "物理"};
    registry.Contribute(kComponentPoint, kCharacter);
    // 重力の場 (docs/GRAVITY.md): 場所ごとの重力。ワールドが固定ステップごとに集める (Gravity.h)。
    static const ComponentInfo kGravityField{.type = &reflect::TypeOf<GravityField>, .folder = "物理"};
    registry.Contribute(kComponentPoint, kGravityField);
    // 関節: 1 つの物に何個でも (docs/PHYSICS_JOINTS.md)。
    static const ComponentInfo kJoint{.type = &reflect::TypeOf<Joint>, .multiple = true, .folder = "物理"};
    registry.Contribute(kComponentPoint, kJoint);
    // シーンの 重力 (シーンごとに自分の)。
    static const game_production::SceneSettingInfo kSettings{.type = &reflect::TypeOf<PhysicsSettings>};
    registry.Contribute(game_production::kSceneSettingPoint, kSettings);
    // ゲームの設定の「当たる組み合わせ」(レイヤーごとに当たる相手: CollisionLayers.h)。
    static const game_production::GameSettingInfo kLayers{&reflect::TypeOf<CollisionLayers>};
    registry.Contribute(game_production::kGameSettingPoint, kLayers);
    // ワールドはゲーム設定の 物理の刻み で進む (スクリプトの Tick のあと; フックはその後)。
    static const game_production::SystemInfo kSystem{"物理", game_production::SystemPhase::Fixed, 0, &RunPhysics};
    registry.Contribute(game_production::kSystemPoint, kSystem);
    // スクリプト: 力、速さ、レイ、キャラクター、関節、下に降りる (sdk/RMPhysics.h)。
    registry.Contribute(game_production::kScriptApiPoint, ScriptPhysicsPart());
    registry.Contribute(game_production::kScriptApiPoint, ScriptPhysicsPart2());
    registry.Contribute(game_production::kScriptApiPoint, ScriptPhysicsPart3());
    registry.Contribute(game_production::kScriptApiPoint, ScriptPhysicsPart4());
    registry.Contribute(game_production::kScriptApiPoint, ScriptPhysicsPart5());
    registry.Contribute(game_production::kScriptApiPoint, ScriptPhysicsPart6());
    registry.Contribute(game_production::kScriptApiPoint, ScriptPhysicsPart7());
    registry.Contribute(game_production::kScriptApiPoint, ScriptPhysicsPart8());
    registry.Contribute(game_production::kScriptApiPoint, ScriptPhysicsPart9());
    registry.Contribute(game_production::kScriptApiPoint, ScriptPhysicsPart10());
    // 当たりの形の線 (デバッグコンソールで出し入れする。式は ShapeLines.h の 1 本)。
    static const game_production::PlayLinesInfo kPlayLines{"physics", "物理", &GameShapeLines};
    registry.Contribute(game_production::kPlayLinesPoint, kPlayLines);
}

}  // namespace rm::physics

RM_RUNTIME_ENTRY(rm_engine, physics, rm::physics::RegisterRuntime)
