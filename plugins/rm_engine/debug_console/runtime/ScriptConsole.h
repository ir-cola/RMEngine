#pragma once
// スクリプトの部分 rm_engine.debug_console.console (sdk/RMConsole.h・RMConsoleAbi.h)。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::debug_console {

const game_production::ScriptApiPart& ScriptConsolePart();

}  // namespace rm::debug_console
