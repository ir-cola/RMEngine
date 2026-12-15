#pragma once
// スクリプトの API のデカールの部分 (sdk/RMDecals.h / RMDecalsAbi.h): rm::Decals(見本).Stamp で、見本の部品「デカール」の
// DecalStamps (RM_TRANSIENT) に足す。切り出して描くのは描き手 (DecalMeshes.h)、時間を進めるのはシステム (Register.cpp)。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::decals {

const game_production::ScriptApiPart& ScriptDecalsPart();

}  // namespace rm::decals
