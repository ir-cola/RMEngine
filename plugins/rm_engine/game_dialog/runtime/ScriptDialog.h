#pragma once
// スクリプトの部分 rm_engine.game_dialog.dialog (sdk/RMDialog.h・RMDialogAbi.h)。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::game_dialog {

const game_production::ScriptApiPart& ScriptDialogPart();

}  // namespace rm::game_dialog
