#pragma once
// 丸い筆が塗るマス (純粋。どのソフトの言葉も知らない。tests/TestClimate.cpp でテストする)。気候の地図の筆が使い、
// 後の地形の筆も使う (docs/TILEMAP.md 11-3: マス目に塗る計算は核に 1 か所)。マスの番号は floor(座標 / マスの大きさ)。
//
//   const CircleBox box = CircleBounds(x, y, radius, cellSize);   // 円を囲むマスの長方形と真ん中のマス
//   ForCircleCells(x, y, radius, cellSize, box.mn, box.mx, [&](Cell c, double d2, bool middle) { ... });
//
// 円の中に「真ん中が入る」マスを塗る。円が小さくても、真ん中のマス 1 つはいつも塗る。

#include "core/paint/GridPaint.h"

#include <functional>

namespace rm::paint {

// マスの番号の上限 (±10 億。幅を足しても int があふれない)。
inline constexpr int kCellEdge = 1000000000;
// 座標 / マスの大きさ を、マスの番号に (floor。±kCellEdge で止める)。
int FloorCell(double v);

struct CircleBox {
    Cell middle;  // 円の真ん中のマス
    Cell mn, mx;  // 円を囲むマスの長方形 (両端を含む。真ん中のマスはいつも中)
};
// 真ん中 (`x`, `y`)・半径 `radius` (世界の単位。負・数でない: 0) の円。`cellSize` は呼ぶ側で正にしておく。
CircleBox CircleBounds(float x, float y, float radius, float cellSize);
// 長方形 `mn` .. `mx` (CircleBounds の物を呼ぶ側で狭めてよい) の中で、真ん中が円の中に入るマスと真ん中のマスを、
// 下の行から左から右へ `fn(cell, d2, middle)` に渡す。d2: マスの真ん中から円の真ん中までの距離の 2 乗、
// middle: 円の真ん中のマス (円の外でも渡す)。
void ForCircleCells(float x, float y, float radius, float cellSize, Cell mn, Cell mx, const std::function<void(Cell cell, double d2, bool middle)>& fn);
// 筆を (dx, dy) 動かしたとき、前の場所から今の場所までに丸い筆を押す回数 (半径の 3 割ごと・マスの半分より細かくは
// しない。速く動かしても途切れない)。1 〜 10000。前の場所から i / n の所に押す (i = 1 .. n)。
int StampCount(float dx, float dy, float radius, float cellSize);

}  // namespace rm::paint
