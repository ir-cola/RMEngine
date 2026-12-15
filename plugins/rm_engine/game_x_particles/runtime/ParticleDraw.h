#pragma once
// ゲーム制作 × パーティクル - 3D の絵 (ゲーム制作 × 3D の WorldDrawer) に出すパーティクル。
// 動かすのは 2D の絵と同じ ParticleRunner (ParticleRunner.h)。ここは 3D の絵の中に描くことと、
// 絵の直近のフレームの深度を次のフレームの当たる相手に渡すことだけ。

#include "rm_engine/game_x_3d/runtime/WorldDraw.h"
#include "rm_engine/game_x_particles/runtime/ParticleRunner.h"
#include "rm_engine/particles/runtime/ParticleShader.h"

#include <memory>

namespace rm::game_x_particles {

std::unique_ptr<game_x_3d::WorldDrawer> CreateParticleDraw();

// パーティクルのシェーダーが受け取る形にした、3D の絵のカメラ。
particles::ViewConstants ViewOf(const space3d::ExtraDrawContext& c);

}  // namespace rm::game_x_particles
