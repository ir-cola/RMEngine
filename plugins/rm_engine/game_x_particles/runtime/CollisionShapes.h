#pragma once
// ゲーム制作 × パーティクル - パーティクルがぶつかる形 (組み込みモジュール 当たる: コライダー):
// コライダーの種類を知っている側が、シーンのものを形にする方法を出す (コネクター
// パーティクル × 物理: 物理プラグインの コライダー と キャラクター)。各絵が 1 フレームに 1 回集める。
//
//   static const game_x_particles::CollisionShapesInfo kShapes{&Gather};
//   registry.Contribute(game_x_particles::kCollisionShapesPoint, kShapes);

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/particles/runtime/ParticleShader.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <functional>
#include <vector>

namespace rm::game_x_particles {

// RuntimeRegistry の口: 項目は CollisionShapesInfo (static)。
inline constexpr char kCollisionShapesPoint[] = "rm_engine.game_x_particles.collision_shapes";

// 2D の絵の粒 (平面 z = 0 に置いて動かす) が奥行きに散っても見えて当たる幅: z が -kFlatDepth .. kFlatDepth。
// 平面の形 (コライダー (2D)) はこの奥行きまで伸ばした形で渡す (2026-12-14)。
inline constexpr float kFlatDepth = 10000.f;

struct CollisionShapesInfo {
    // シーンの形を `out` に足す。`world`: エンティティがどこにあるか (null: 出ていない - オフ)。
    void (*gather)(const game_production::Scene& scene, const std::function<const space3d::Mat4*(int entity)>& world,
                   std::vector<particles::CollisionShape>& out) = nullptr;
    // シーンの重力の場を `out` に足す (力 モジュールの「重力の場に従う」。GravityFieldGpu の並べ方で。null: 出さない)。
    // `world` が null の物 (この絵の空間に居ない: 3D の絵の 2D の物など) の場は入れない。
    void (*gatherGravity)(const game_production::Scene& scene, const std::function<const space3d::Mat4*(int entity)>& world,
                          std::vector<particles::GravityFieldGpu>& out) = nullptr;
};

}  // namespace rm::game_x_particles
