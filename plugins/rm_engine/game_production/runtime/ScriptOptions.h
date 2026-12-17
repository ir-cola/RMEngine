#pragma once
// スクリプトの API (sdk/RMOptions.h): 遊ぶ人の設定 (ScriptWorld::options)。ゲーム制作の kScriptApiPoint で出す。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::game_production {

const ScriptApiPart& ScriptOptionsPart();
// 遊ぶ人の設定が変わった: スクリプトに OnEvent("OptionsChanged") を送る (このフレームの Tick の後に届く)。
void TellOptionsChanged(ScriptWorld& world);

}  // namespace rm::game_production
