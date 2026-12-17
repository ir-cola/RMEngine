#pragma once
// 実績の知らせの札を描く (ゲームの画面の上: ScreenDrawer)。中身は実績のサービス (AchievementService) の列と、置き場所 (Notice.h)。
// 色はゲームの中なのでエディターのテーマではなく、ここの kLook の 1 か所 (デバッグコンソールと同じ)。

#include "rm_engine/game_production/runtime/GameDraw.h"

#include <memory>

namespace rm::achievements {

std::unique_ptr<game_production::ScreenDrawer> CreateNoticeDrawer();
const game_production::ScreenDrawInfo& NoticeDrawPart();

}  // namespace rm::achievements
