#pragma once
// スクリプト API のゲームの AI の部分 (sdk/RMAI.h / RMAIAbi.h)。再生しているシーンの AI の世界 (AiWorld.h) を読む。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::game_ai {

const game_production::ScriptApiPart& ScriptAiPart();  // 版 1

}  // namespace rm::game_ai
