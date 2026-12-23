#pragma once
// コネクター パーティクル × 物理 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは
// RM_RUNTIME_ENTRY で呼ぶ): 物理プラグインの コライダー (箱・球・カプセル; メッシュとトリガーは除く) と
// キャラクター を、粒が当たる形にする (ゲーム制作 × パーティクル の CollisionShapes.h)。部品「重力の場」を、
// 粒の重力の場 (力 モジュールの「重力の場に従う」) にする (docs/GRAVITY.md G4c)。

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/physics/runtime/Gravity.h"
#include "rm_engine/particles/runtime/ParticleShader.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <functional>
#include <span>
#include <vector>

namespace rm::particles_x_physics {

void RegisterRuntime(RuntimeRegistry& registry);

// シーンのコライダーをワールドの形にしたもの (`world`: エンティティの位置; null: 切ってある)。
void GatherShapes(const game_production::Scene& scene, const std::function<const space3d::Mat4*(int entity)>& world,
                  std::vector<particles::CollisionShape>& out);

// 置いた重力の場 1 つを GPU の形に (形「面」は中心の点へ: GPU はコライダーの面を知らない)。
particles::GravityFieldGpu GpuFieldOf(const physics::GravitySource& s);
// 場の一覧を GPU の並べ方に: 優先度の大きい順 → 範囲のある物が先 (同じ組の中は元の順)。kMaxGravityFields 個まで。
std::vector<particles::GravityFieldGpu> GpuFieldsOf(std::span<const physics::GravitySource> sources);
// シーンの重力の場のうち、`world` が null でない物 (この絵の空間に居る物) の場を `out` に足す。
void GatherGravity(const game_production::Scene& scene, const std::function<const space3d::Mat4*(int entity)>& world,
                   std::vector<particles::GravityFieldGpu>& out);

}  // namespace rm::particles_x_physics
