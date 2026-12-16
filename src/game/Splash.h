#pragma once
// 起動のロゴを描く (設計 docs/NEXT_DESIGN.md 16 章)。書き出したゲーム (game/Player.cpp) と、書き出しの画面の
// 「試しに見る」(プラグイン ゲーム制作) が、この 1 本を使う (憲法 3)。並びと時間は game/SplashPlan.h。

#include "game/SplashPlan.h"
#include "ui/Painter.h"

#include <d2d1_1.h>

namespace rm::game {

// `area` を背景の色で塗り、その真ん中 (SplashLogoRect) に絵を `alpha` の濃さで描く。tint: 1 色の絵を、背景の上で
// 目立つ白か黒 (InkOn) で。image が null なら背景だけ。
void DrawSplash(ui::Painter& p, const ui::Rect& area, Color background, ID2D1Bitmap* image, bool tint, float alpha);

}  // namespace rm::game
