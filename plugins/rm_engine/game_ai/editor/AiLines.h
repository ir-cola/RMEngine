#pragma once
// ゲームの AI (エディター) - シーンビューの線 (docs/GAME_AI.md 6 章): 視界の扇・聞こえる距離の点線の円・見えている相手への
// 実線・見失った相手の最後に見た所の × と点線・Play 中は今の様子の文字。止めているときは選んだ物だけ、Play 中は AI の物全部
// (部品「目と耳」の「シーンビューに線」を切った物は出さない)。

#include "rm_engine/game_production/runtime/DebugDraw.h"
#include "rm_engine/game_production/runtime/Scene.h"

#include <span>

namespace rm::game_ai {

// 口 scene_lines (lines) の中身。
void AiSceneLines(const game_production::Scene& scene, std::span<const int> selection, bool all, game_production::DebugDraw& out);

}  // namespace rm::game_ai
