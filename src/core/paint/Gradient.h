#pragma once
// グラデーション: 2 点の間で色を変え、レイヤー全体に重ねる。純粋 - tests/TestPaint.cpp。設計: docs/PAINT.md 4 章。
//
//   Gradient g{GradientShape::Linear, 0, 0, 100, 0, {{0, 1, 0, 0, 1}, {1, 0, 0, 1, 1}}};   赤 → 青
//   DrawGradient(before, out, g, 1.f, false, nullptr, out.Bounds());

#include "core/paint/Raster.h"

#include <span>
#include <vector>

namespace rm::paint {

enum class GradientShape : uint8_t {
    Linear,  // 始めの点から終わりの点の向きへ (その向きに直角な線の上は同じ色)
    Radial,  // 始めの点が中心、終わりの点までが半径の円
};

// 色の点: 位置 (0..1) と色 (0..1。ストレートアルファ)。
struct GradientStop {
    float pos = 0;
    float r = 0, g = 0, b = 0, a = 1;
};

struct Gradient {
    GradientShape shape = GradientShape::Linear;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // 始めと終わり (絵のピクセル)
    std::vector<GradientStop> stops;      // 位置の順でなくてよい (使うときに並べる)
};

// 点 (px, py) のグラデーションの位置 (0..1。始めより前は 0、終わりより先は 1)。2 点が同じ: 1。
float GradientT(const Gradient& g, float px, float py);
// 位置 t の色 (色の点の間を、乗算済みアルファでつなぐ: 透明へのぼかしが黒ずまない)。点が無い: 透明。
// 最初の点より前は最初の色、最後の点より先は最後の色。
GradientStop GradientColor(std::span<const GradientStop> stops, float t);
// `before` にグラデーションを重ねた絵を `out` (同じ大きさ) の `r` の中に書く。opacity 0..1。lockAlpha: 透明度は
// 変えず色だけ (透明の所を守る)。clip: 絵と同じ大きさのマスク (0..255。範囲選択。null: 全部)。
void DrawGradient(const Raster& before, Raster& out, const Gradient& g, float opacity, bool lockAlpha, const std::vector<uint8_t>* clip, IRect r);

}  // namespace rm::paint
