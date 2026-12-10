#include "rm_engine/game_dialog/runtime/Register.h"

#include "rm_engine/game_dialog/runtime/DialogBox.h"
#include "rm_engine/game_dialog/runtime/DialogService.h"
#include "rm_engine/game_dialog/runtime/ScriptDialog.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::game_dialog {

void RegisterRuntime(RuntimeRegistry& registry) {
    static const game_production::ComponentInfo kBox{.type = &reflect::TypeOf<DialogBox>, .folder = "UI"};
    registry.Contribute(game_production::kComponentPoint, kBox);
    // 会話を動かす (ゲーム UI のサービスの後に作られる: このプラグインはゲーム UI を前提にする)。
    static const game_production::PlayServiceInfo kService{kDialogServiceName, &CreateDialogService, "会話"};
    registry.Contribute(game_production::kPlayServicePoint, kService);
    // スクリプト: sdk/RMDialog.h。
    registry.Contribute(game_production::kScriptApiPoint, ScriptDialogPart());
    // スクリプトが RMDialog.h を include していれば、会話の窓が無くても書き出したゲームに入れる。
    static const game_production::ScriptHeaderInfo kHeader{"RMDialog.h"};
    registry.Contribute(game_production::kScriptHeaderPoint, kHeader);
}

}  // namespace rm::game_dialog

// 書き出したゲームの生成された main が呼ぶ (ゲーム UI の後: 会話のサービスはその後に動く)。
RM_RUNTIME_ENTRY(rm_engine, game_dialog, rm::game_dialog::RegisterRuntime)
