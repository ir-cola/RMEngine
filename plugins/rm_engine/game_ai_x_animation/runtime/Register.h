#pragma once
// ゲームの AI × アニメーション のランタイム部分 (docs/GAME_AI.md 1 章)。plugins/RuntimePlugins.cpp に並べる。
//
//   param_feed (ゲーム制作 × アニメーションの口)  AI の値をアニメーターのパラメーターへ: 状態の番号・見えている・気づいている・
//                                                 相手までの距離・着いた (部品「アニメーター」の「パラメーターの送り手」で選ぶ)
//   attack_signal (ゲームの AI の口)              状態の動き「攻撃」の合図で、同じ物のアニメーターの状態とルールに、状態の
//                                                 「アニメのトリガー」を入れる (3D の部品「アニメーター」。2D のスプライトは
//                                                 スクリプトの OnEvent("AIAttack") から)

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"

#include <string_view>

namespace rm::game_ai_x_animation {

void RegisterRuntime(RuntimeRegistry& registry);

// 口の値 (テスト用に出す)。AI でない・Play していない: 0 (状態の番号は -1)。
float StateNumber(game_production::Scene& scene, int entity);
float Seen(game_production::Scene& scene, int entity);
float Aware(game_production::Scene& scene, int entity);
float TargetDistance(game_production::Scene& scene, int entity);
float Arrived(game_production::Scene& scene, int entity);
// 合図: アニメーターにトリガーを入れる (アニメーターが無い: 何もしない)。
void SendTrigger(game_production::Scene& scene, int entity, std::string_view trigger);

}  // namespace rm::game_ai_x_animation
