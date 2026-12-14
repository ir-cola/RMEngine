#pragma once
// デバッグの文字 (DebugDraw::Texts: rm::Debug::Text / ScreenText) を描く 1 本の道。エディターのゲームビューとシーンビュー
// (自分の ui::Painter で DrawDebugTexts) も、書き出したゲームの描き手 (DebugTextPainter) も、ここを通る。
// どんな背景でも読めるよう、黒い影を付けて描く。色はスクリプトが決める (エディターのテーマに左右されない)。

#include "rm_engine/game_production/runtime/DebugDraw.h"
#include "rm_engine/game_production/runtime/GameDraw.h"
#include "ui/Painter.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>

namespace rm::game_production {

// 文字の点を描く所の DIP へ (nullopt: 描かない - カメラの後ろ)。
using DebugTextPlace = std::function<std::optional<Vec2>(Vec3)>;

// `space` の文字を `p` (Begin 済み) に描く。画面の文字 (Screen) はその点が文字の左上、世界・平面の文字はその点が
// 文字の真ん中の下。`scale`: 文字の大きさに掛ける。
void DrawDebugTexts(ui::Painter& p, std::span<const DebugText> texts, DebugSpace space, const DebugTextPlace& place, float scale = 1);

// 自分の Painter を持って dc に描く (書き出したゲームの描き手)。Begin / End もここで。
class DebugTextPainter {
public:
    void Draw(platform::Gfx& gfx, ID2D1DeviceContext* dc, std::span<const DebugText> texts, DebugSpace space, const DebugTextPlace& place,
              float scale = 1);

private:
    ui::Painter painter_;
    bool ready_ = false;
    uint64_t generation_ = 0;
};

// 画面の文字 (Screen) をゲームの画面の上に描く ScreenDrawer (ScreenDrawFrame::debug を読む)。どちらのホストも、
// 口のもの (ゲーム UI ...) と一緒に order の順に並べる (ゲーム UI の上、デバッグコンソールの下)。
const ScreenDrawInfo& DebugTextScreenDraw();

}  // namespace rm::game_production
