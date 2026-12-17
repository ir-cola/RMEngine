#pragma once
// ゲームの AI - ほかのプラグインがつなぐ口 (RuntimeRegistry。docs/GAME_AI.md 1 章)。ゲームの AI はアニメーションを知らない:
// つなぎ ゲームの AI × アニメーション (game_ai_x_animation) が、攻撃の合図をアニメーターのトリガーにする。
//
//   // つなぎの runtime/Register.cpp で:
//   static const game_ai::AttackSignalInfo kSignal{&SendTrigger};
//   registry.Contribute(game_ai::kAttackSignalPoint, kSignal);

#include "rm_engine/game_production/runtime/Scene.h"

#include <string_view>

namespace rm::game_ai {

// 攻撃の合図 (状態の動き「攻撃」が相手に届いて、間の秒ごと)。項目は AttackSignalInfo (static)。
inline constexpr char kAttackSignalPoint[] = "rm_engine.game_ai.attack_signal";

struct AttackSignalInfo {
    // `entity` が合図を送った。`trigger`: 状態の「アニメのトリガー」(空でない)。
    void (*send)(game_production::Scene& scene, int entity, std::string_view trigger) = nullptr;
};

}  // namespace rm::game_ai
