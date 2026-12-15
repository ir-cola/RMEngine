#pragma once
// スクリプトの API のラグドールの部分 (sdk/RMRagdoll.h / RMRagdollAbi.h): rm::Ragdoll::Enable などで、部品「ラグドール」の
// 欄を書き、Play の間の体 (RagdollWorld.h) を押す・調べる。ゲーム制作の kScriptApiPoint で提供する (物理の表とは別の表)。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::animation_x_physics {

const game_production::ScriptApiPart& ScriptRagdollPart();

}  // namespace rm::animation_x_physics
