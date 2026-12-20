#pragma once
// スクリプトの API のエフェクトの部分 (sdk/RMEffects.h / RMEffectsAbi.h): rm::Effects::Play などを、再生しているシーンの
// EffectWorld に頼む。ゲーム制作の kScriptApiPoint で提供する。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::game_x_effects {

const game_production::ScriptApiPart& ScriptEffectsPart();

}  // namespace rm::game_x_effects
