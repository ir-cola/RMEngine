#include "rm_engine/animation_x_physics/runtime/Register.h"

#include "core/reflect/Reflect.h"
#include "rm_engine/animation_x_physics/runtime/Ragdoll.h"
#include "rm_engine/animation_x_physics/runtime/RagdollWorld.h"
#include "rm_engine/animation_x_physics/runtime/ScriptRagdoll.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_animation/runtime/GroundProbe.h"
#include "rm_engine/game_x_animation/runtime/RootMotionSink.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"

#include <cmath>

namespace rm::animation_x_physics {

bool TakeRootMotion(game_production::Scene& scene, int entity, Vec3 worldMove, float dt) {
    if (!(dt > 0) || !std::isfinite(dt)) return false;
    const game_production::SceneEntity* e = scene.Find(entity);
    const game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<physics::Character>().name) : nullptr;
    if (!c || !c->Known()) return false;
    // 横だけ (縦は使わない: 重力とジャンプは物理。docs/ANIMATION.md 6 章の 11)。
    Vec3 v{worldMove.x / dt, 0, worldMove.z / dt};
    if (!std::isfinite(v.x) || !std::isfinite(v.z)) v = {0, 0, 0};
    return physics::WorldOf(scene).Move(scene, entity, v);
}

std::optional<game_x_animation::GroundHit> CastGround(game_production::Scene& scene, Vec3 from, Vec3 dir, float max, int ignore) {
    physics::PhysicsWorld* w = physics::FindWorldOf(scene);  // (まだ物理が動いていない: 地面は分からない)
    if (!w) return std::nullopt;
    const auto hit = w->Raycast(from, dir, max, ignore, w->LayersHitBy(scene, ignore));  // (体が通り抜ける物に足を乗せない)
    if (!hit) return std::nullopt;
    return game_x_animation::GroundHit{hit->point, hit->normal};
}

void RegisterRuntime(RuntimeRegistry& registry) {
    static const game_x_animation::RootMotionSinkInfo kSink{&TakeRootMotion};
    registry.Contribute(game_x_animation::kRootMotionPoint, kSink);
    // 足の IK の地面: 物理の光線 (自分のキャラクターの体には当たらない)。
    static const game_x_animation::GroundProbeInfo kGround{&CastGround};
    registry.Contribute(game_x_animation::kGroundPoint, kGround);
    // ラグドール (docs/RAGDOLL.md): 部品・アニメーション (100) の前に体 → 骨・物理 (0) の前にモーターと上の端・スクリプト rm::Ragdoll。
    static const game_production::ComponentInfo kRagdoll{.type = &reflect::TypeOf<Ragdoll>, .space = "3d", .folder = "物理"};
    registry.Contribute(game_production::kComponentPoint, kRagdoll);
    static const game_production::SystemInfo kRagdolls{"ラグドール", game_production::SystemPhase::Frame, 95, &RunRagdolls};
    registry.Contribute(game_production::kSystemPoint, kRagdolls);
    static const game_production::SystemInfo kRagdollsFixed{"ラグドール (前)", game_production::SystemPhase::Fixed, -2, &RunRagdollsFixed};
    registry.Contribute(game_production::kSystemPoint, kRagdollsFixed);
    registry.Contribute(game_production::kScriptApiPoint, ScriptRagdollPart());
}

}  // namespace rm::animation_x_physics

RM_RUNTIME_ENTRY(rm_engine, animation_x_physics, rm::animation_x_physics::RegisterRuntime)
