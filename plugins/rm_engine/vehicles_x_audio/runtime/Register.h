#pragma once
// つなぎ 乗り物 × 音 (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ): 部品
// 「エンジンの音」「自転車の音」と、それを音源に写すシステム「エンジンの音」「自転車の音」(Frame。音のサービスはシステムの後に音源を読む)。

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Systems.h"

namespace rm::vehicles_x_audio {

void RegisterRuntime(RuntimeRegistry& registry);

// システム「エンジンの音」: 部品「乗り物」と「エンジンの音」のある物の、最初の「音源」のピッチと音量を書く。
void RunEngineSounds(game_production::SystemContext& ctx);
// システム「自転車の音」: 部品「乗り物」と「自転車の音」のある物の、チェーンとタイヤの音に指した物の「音源」を書く。
void RunBicycleSounds(game_production::SystemContext& ctx);

}  // namespace rm::vehicles_x_audio
