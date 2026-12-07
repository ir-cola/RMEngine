#pragma once
// スクリプトの API の Tween の部分 (sdk/RMTween.h / RMTweenAbi.h): rm::Tween::MoveTo などを、再生しているシーンの
// TweenWorld に頼む。ゲーム制作の kScriptApiPoint で提供する。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::tween {

const game_production::ScriptApiPart& ScriptTweenPart();

}  // namespace rm::tween
