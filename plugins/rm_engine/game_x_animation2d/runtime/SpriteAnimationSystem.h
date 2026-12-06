#pragma once
// ゲーム制作 × 2D アニメーション - システム「スプライトのアニメーター」(Frame): 状態とルール・コマのクリップ集を読み、
// ルールを進め、コマを進めて、同じエンティティのスプライトの画像・切り方・コマを書き、コマのイベントを送る。
// 今の「スプライトのアニメーション」の後に動く (両方あればアニメーターが勝つ)。

#include "rm_engine/game_production/runtime/Systems.h"

namespace rm::game_x_animation2d {

void RunSpriteAnimators(game_production::SystemContext& ctx);

}  // namespace rm::game_x_animation2d
