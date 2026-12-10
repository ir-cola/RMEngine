#pragma once
// デバッグコンソールを描く (ゲームの画面の一番上: ScreenDrawer)。中身はこの Play のサービス (ConsoleService) を読むだけ。
// 場所の数は ConsoleLayout.h (サービスと同じ物)。色はゲームの中なのでエディターのテーマではなく、ここの kLook の 1 か所。

#include "rm_engine/game_production/runtime/GameDraw.h"

#include <memory>

namespace rm::debug_console {

std::unique_ptr<game_production::ScreenDrawer> CreateConsoleDrawer();
const game_production::ScreenDrawInfo& ConsoleDrawPart();

}  // namespace rm::debug_console
