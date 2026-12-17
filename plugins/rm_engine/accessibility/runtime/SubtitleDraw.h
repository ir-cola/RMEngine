#pragma once
// 字幕の帯を描く (ゲーム制作の口 kScreenDrawPoint。エディターの Play と書き出したゲーム)。

#include "rm_engine/game_production/runtime/GameDraw.h"

#include <memory>

namespace rm::accessibility {

std::unique_ptr<game_production::ScreenDrawer> CreateSubtitleDrawer();
const game_production::ScreenDrawInfo& SubtitleDrawPart();

}  // namespace rm::accessibility
