#pragma once
// ゲーム制作 × エフェクト - 3D の絵 (ゲーム制作 × 3D の WorldDrawer) に出すエフェクト (docs/EFFECTS.md 2-5)。
//
//   再生中 (Play・書き出したゲーム)   システム「エフェクト」の時刻 (EffectWorld) で、出している物を描く
//   止まっているエディター             選んだ物を、自分の時計でくり返し見せる (くり返さない物は終わって 1 秒あけて始めから)
//
// 1 つの物の再生は EffectInstance (タブのプレビューと同じ物)。

#include "rm_engine/game_x_3d/runtime/WorldDraw.h"

#include <memory>

namespace rm::game_x_effects {

std::unique_ptr<game_x_3d::WorldDrawer> CreateEffectDraw();

// 止まっているエディターで、くり返さないエフェクトを始めからやり直すまでの間 (秒)。
inline constexpr float kPreviewRest = 1.0f;

}  // namespace rm::game_x_effects
