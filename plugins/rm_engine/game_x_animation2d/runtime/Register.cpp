#include "rm_engine/game_x_animation2d/runtime/Register.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_animation2d/runtime/ScriptSpriteAnimator.h"
#include "rm_engine/game_x_animation2d/runtime/SpriteAnimationSystem.h"
#include "rm_engine/game_x_animation2d/runtime/SpriteAnimator.h"

namespace rm::game_x_animation2d {

void RegisterRuntime(RuntimeRegistry& registry) {
    static const game_production::ComponentInfo kAnimator{.type = &reflect::TypeOf<SpriteAnimator>, .folder = "2D"};
    registry.Contribute(game_production::kComponentPoint, kAnimator);
    // 「スプライトのアニメーション」(order 0) の後: 両方あればアニメーターが勝つ。
    static const game_production::SystemInfo kSystem{"スプライトのアニメーター", game_production::SystemPhase::Frame, 100, &RunSpriteAnimators};
    registry.Contribute(game_production::kSystemPoint, kSystem);
    registry.Contribute(game_production::kScriptApiPoint, ScriptSpriteAnimatorPart());
}

}  // namespace rm::game_x_animation2d

RM_RUNTIME_ENTRY(rm_engine, game_x_animation2d, rm::game_x_animation2d::RegisterRuntime)
