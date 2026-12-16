#pragma once
// スクリプトの API の「斬る」の部分 (sdk/RMSlice.h / RMSliceAbi.h): rm::Slice::Cut などで、部品「斬れる」の付いた物を
// 斬る。ゲーム制作の kScriptApiPoint で提供する。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::game_x_mesh_edit {

const game_production::ScriptApiPart& ScriptSlicePart();

}  // namespace rm::game_x_mesh_edit
