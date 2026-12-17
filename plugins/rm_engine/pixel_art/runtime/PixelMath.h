#pragma once
// ドット絵の見え方の計算 (docs/NEXT_DESIGN.md 8-b): 小さな画面 (例 320 x 180) に描いて整数倍で広げる・
// ピクセルの大きさをそろえる・描くときだけ位置をピクセルの格子にそろえる。どの機能も知らない (数だけ)。
// 純粋 - tests/TestPixelArt.cpp でテストする。
//
//   PlaceScaled(320, 180, {0, 0, 1366, 768}, 1, true)   → 4 倍 (1280 x 720) を真ん中に、ふちは残す
//   UniformTexels(2.6f)                                   → 3 (絵の 1 ピクセル = 小さな画面の 3 ピクセル)
//   SnapCenter(1.03f, 0.0625f, 320)                       → 1.0 (格子の上。奇数のピクセル数なら半分ずらす)

namespace rm::pixel_art {

// 小さな画面の一辺の上限 (ピクセル)。これより大きい絵は作らない。
inline constexpr int kMaxPixels = 4096;

// 画面の上の長方形 (DIP)。
struct Area {
    float x = 0, y = 0, w = 0, h = 0;
    bool operator==(const Area&) const = default;
};

// 小さな画面を広げて置く所。
struct Placement {
    Area dest;      // 置く所 (DIP。本当のピクセルの境目に合わせてある)
    int scale = 0;  // 本当のピクセルで何倍か (> 0)。< 0: 入らないので 1 / -scale に縮めた。0: 整数倍でない (いっぱいに)
};

// lowW x lowH の小さな画面を、`area` の真ん中に広げて置く。`pixelsPerDip`: DIP 1 つの本当のピクセルの数 (DPI / 96)。
// `integer`: 本当のピクセルで整数倍に (入らなければ 1/n に縮める。余りはふちに残す)。そうでなければ縦横比を保って
// 入るだけ大きく (整数倍でなくてよい)。どちらも位置と大きさは本当のピクセルの境目にそろえる。
Placement PlaceScaled(int lowW, int lowH, const Area& area, float pixelsPerDip, bool integer);

// 画面の一部 (分けた画面の 1 つ: 全体 `whole` のうちの `part`。単位は何でもよい) に当たる小さな画面のピクセル数。
// `full`: 画面全体のピクセル数。1 〜 kMaxPixels。
int PartPixels(int full, float part, float whole);

// 絵の 1 ピクセルが小さな画面の何ピクセルになるか (`t`) を、そろう値にする: 1 以上なら一番近い整数、
// 1 より小さければ 1 / 整数 (どのピクセルも同じ大きさで見える)。0 以下: 1。
float UniformTexels(float t);

// カメラの中心 (平面の単位) を格子 (`step`: 小さな画面の 1 ピクセルの長さ) にそろえる。`pixels`: その向きの
// 小さな画面のピクセル数。偶数なら格子の上に、奇数なら半分ずらす (画面の真ん中がピクセルの真ん中に来るので)。
// そうすると、格子の上の点はいつも小さな画面のピクセルの境目に来る。step <= 0: そのまま。
float SnapCenter(float center, float step, int pixels);

// 物の角 (平面の単位) を格子にそろえるために動かす量 (-step/2 〜 step/2)。step <= 0: 0。
float SnapOffset(float corner, float step);

}  // namespace rm::pixel_art
