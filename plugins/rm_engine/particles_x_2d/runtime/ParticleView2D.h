#pragma once
// パーティクル × 2D - 2D の絵で粒を動かし描くための、純粋な形の変え方 (I/O も描画もしない)。
// tests/TestParticles2D.cpp でテストする。
//
// 粒は 3D と同じ仕組み (particles の EffectPlayer) で、平面を z = 0 に置いた 3D の世界で動く。
// 2D のカメラは、奥 (+Z から -Z へ) を見る平行投影: 粒は画面の右と上を向く四角になる。

#include "rm_engine/game_x_2d/runtime/World2D.h"
#include "rm_engine/game_x_particles/runtime/CollisionShapes.h"
#include "rm_engine/game_x_particles/runtime/ParticleSystem.h"
#include "rm_engine/particles/runtime/ParticleShader.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space2d/runtime/View2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

namespace rm::particles_x_2d {

// 2D の粒が奥行き (Z) に散らばっても見える幅: z が -kDepthRange .. kDepthRange の粒は描く
// (組み込みの「形」は 3D の向きにも出す。2D の絵では奥行きは見えないだけ)。平面の形もここまで伸ばして当てる。
inline constexpr float kDepthRange = game_x_particles::kFlatDepth;

// 平面のワールド行列 (Transform 2D) を、平面 z = 0 に置いた 3D の行列にしたもの (X と Y はそのまま、Z は (0, 0, 1))。
space3d::Mat4 PlaneWorld(const space2d::Mat3& world);

// カメラ (2D) で画面の長方形 `viewport` (DIP) に映すときの、粒のシェーダーのカメラ: 平面の点 -> その長方形の
// クリップ座標 (z は kDepthRange で 0 .. 1)。右と上は画面の右と上のワールドでの向き (カメラの回転)。
// カメラのある所は、映す所の真ん中の手前の遠く (伸びる粒とトレイルが、見る向きを +Z と知る)。
particles::ViewConstants ParticleView2D(const space2d::Camera2D& camera, const space2d::ScreenRect& viewport);

// 2D の絵での前後の鍵: スプライトと同じ並べ方 (Transform 2D の並び順、部品の「並び順 (2D)」、階層の順) で
// スプライトの間に入る (2026-12-14 ユーザー)。Y では並べない。
space2d::DrawKey ParticleDrawKey(const game_x_2d::Placed2D& placed, const game_x_particles::ParticleSystem& system);

}  // namespace rm::particles_x_2d
