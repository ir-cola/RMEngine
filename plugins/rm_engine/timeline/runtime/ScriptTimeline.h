#pragma once
// スクリプトの API のタイムラインの部分 (sdk/RMTimeline.h / RMTimelineAbi.h): rm::Timeline::Play などを、再生しているシーンの
// TimelineWorld に頼む。ゲーム制作の kScriptApiPoint で提供する。

#include "rm_engine/game_production/runtime/Scripts.h"

namespace rm::timeline {

const game_production::ScriptApiPart& ScriptTimelinePart();

}  // namespace rm::timeline
