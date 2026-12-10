#include "rm_engine/debug_console/runtime/Register.h"

#include "rm_engine/debug_console/runtime/ConsoleService.h"
#include "rm_engine/debug_console/runtime/ScriptConsole.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <memory>

namespace rm::debug_console {

namespace {

std::unique_ptr<game_production::PlayService> CreateConsoleService(const game_production::PlayHost& host) {
    return std::make_unique<ConsoleService>(host);
}

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    // コンソール (ほかのサービスの後に作られる: 毎フレーム、ほかの物が動いた後に線を描き、打った文字を受ける)。
    static const game_production::PlayServiceInfo kService{kConsoleServiceName, &CreateConsoleService, "デバッグコンソール"};
    registry.Contribute(game_production::kPlayServicePoint, kService);
    // スクリプト: sdk/RMConsole.h。(ScriptHeaderInfo は出さない: include しただけでゲームに入れない。入れるのは書き出しの設定だけ)
    registry.Contribute(game_production::kScriptApiPoint, ScriptConsolePart());
}

}  // namespace rm::debug_console

// (書き出したゲームの入口 RM_RUNTIME_ENTRY は ConsoleDraw.cpp: 描画も一緒に登録する。テストは描画を持たない)
