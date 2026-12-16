#pragma once
// 2D 空間 - 2D のビューの床の格子 (平面の線): カメラの近さに合う刻み (GridFor) で、見えている所だけ。
// 濃い線は GridFor の major ごと。色はテーマのもの。ゲームの 2D シーンビューとパーティクルのタブの 2D の
// プレビューが同じものを描く (憲法 3)。

#include "rm_engine/space2d/runtime/Renderer2D.h"
#include "rm_engine/space2d/runtime/View2D.h"

#include <vector>

namespace rm::space2d {

// `camera` で `viewport` に見える格子の線を `out` に足す。
void AddGridLines(const Camera2D& camera, const ScreenRect& viewport, std::vector<Line2D>& out);

}  // namespace rm::space2d
