#pragma once
// 色を変える: 色相・彩度・明度をずらす・明るさとコントラスト・色の反転・描く色に塗り替える。どれも透明度は変えない。
// 範囲 (マスク) の中だけ、マスクの濃さで混ぜる。純粋 - tests/TestPaint.cpp。設計: docs/PAINT.md 4 章。
//
//   AdjustColors(before, out, &sel.v, r, [&](Rgba8 p) { return ShiftHsv(p, {30, 0, 0}); });   色相を 30 度

#include "core/paint/Raster.h"

#include <functional>
#include <vector>

namespace rm::paint {

// 色相 (度。-180..180)・彩度・明度 (-100..100。+100 で一番強く、-100 で 0)。
struct HsvShift {
    float hue = 0, saturation = 0, value = 0;
};
Rgba8 ShiftHsv(Rgba8 p, const HsvShift& s);
// 明るさ (-100..100: 色に ±1 足す割合)・コントラスト (-100..100: 0.5 を中心に広げる / 縮める。-100 で灰色)。
Rgba8 BrightnessContrast(Rgba8 p, float brightness, float contrast);
Rgba8 InvertRgb(Rgba8 p);
Rgba8 Recolor(Rgba8 p, Rgba8 color);  // 色は `color`、透明度は `p` のまま

// `before` の `r` の中の色を fn で変えて `out` へ (透明度はそのまま。clip: 範囲のマスク (null: 全部)。マスクの濃さで
// 元の色と混ぜる。透明なピクセルはそのまま)。`out` と `before` は同じ大きさ (同じ物でもよい)。
void AdjustColors(const Raster& before, Raster& out, const std::vector<uint8_t>* clip, IRect r, const std::function<Rgba8(Rgba8)>& fn);

}  // namespace rm::paint
