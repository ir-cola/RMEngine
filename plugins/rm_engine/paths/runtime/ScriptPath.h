#pragma once
// スクリプトの API の道の部分 (sdk/RMPath.h / RMPathAbi.h): rm::Path::Play などを、再生しているシーンの
// PathWorld に頼む。ゲーム制作の kScriptApiPoint で提供する。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::path {

const game_production::ScriptApiPart& ScriptPathPart();

}  // namespace rm::path
