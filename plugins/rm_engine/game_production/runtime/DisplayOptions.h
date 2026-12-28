#pragma once
// 遊ぶ人の設定の「画面」の組 (options.json の "display"。docs/NEXT_DESIGN.md 20-2): 表示のしかた・ウィンドウの大きさ・垂直同期・
// 目標 FPS。既定はゲームの設定の「画面」と「目標 FPS」。効かせるのは書き出したゲーム (GamePlayer → game::Host::SetDisplay)。
// エディターの Play では値は変わるが、窓は無いので見た目は変わらない。

#include "base/Math.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/game_production/runtime/GameSettings.h"

#include <vector>

namespace rm::game_production {

class PlayerOptions;
struct PlayerOptionGroup;

RM_STRUCT(Label="画面")
struct DisplayOptions {
    RM_PROPERTY(Edit, Label="表示のしかた") ScreenMode mode = ScreenMode::Windowed;
    RM_PROPERTY(Edit, Label="幅", Min=320, Max=7680) int width = 1280;
    RM_PROPERTY(Edit, Label="高さ", Min=240, Max=4320) int height = 720;
    RM_PROPERTY(Edit, Label="垂直同期") bool vsync = true;
    RM_PROPERTY(Edit, Label="目標 FPS", Min=1, Max=240) int targetFps = 60;
};

inline constexpr char kDisplayOptionGroup[] = "display";  // options.json のキー
const PlayerOptionGroup& DisplayPlayerOptions();

// 遊ぶ人がまだ選んでいないときの値 (ゲームの設定)。
DisplayOptions DisplayDefaultsOf(const GameSettings& settings);
// 今の値: 遊ぶ人の設定。組が無い / null: ゲームの設定。
DisplayOptions DisplayOf(const GameSettings& settings, const PlayerOptions* options);
// Alt+Enter の後の表示のしかた: 全画面 (フルスクリーン・枠なし) ならウィンドウに、ウィンドウなら `cover` (前の全画面) に。
ScreenMode ToggledMode(ScreenMode now, ScreenMode cover);

struct ScreenSize {
    int width = 0, height = 0;
    bool operator==(const ScreenSize&) const = default;
};
// 遊ぶ人に選ばせるウィンドウの大きさ (小さい順): よくある大きさのうち room (DIP) に入る物と、ゲームの設定の大きさ (いつも入れる)。
std::vector<ScreenSize> WindowSizes(Vec2 room, const DisplaySettings& game);

}  // namespace rm::game_production
