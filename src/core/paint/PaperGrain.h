#pragma once
// 紙の目 (鉛筆・色鉛筆・クレヨンなどのざらざら。docs/PAINT.md 7 章・NEXT_DESIGN 17-b)。純粋 - tests/TestPaint.cpp。
// 紙の高さ (0: くぼみ・1: 山) を、絵のピクセルの位置から計算で作る (画像は使わない。2026-12-20 ユーザー:
// 「数種類から選ぶ」)。同じ所はいつも同じ値なので、線を重ねても紙の目はずれない (本物の紙と同じ)。
// 筆の 1 押しの濃さを GrainCoverage で削る: 弱く描くと山にだけ色が付き、強く描くとくぼみまで入る。

#include <cstdint>

namespace rm::paint {

enum class GrainKind : uint8_t {
    None,        // 紙の目なし
    Drawing,     // 画用紙 (細かいざらざら)
    Canvas,      // キャンバス (布の織り目)
    Watercolor,  // 水彩紙 (でこぼこの粒)
    Rough,       // ざらざら (クレヨン・パステル向き。大きな粒)
};

// 紙の高さ (0..1)。x, y は絵のピクセル。scale: 紙の目の大きさ (1: 標準。2: 粒が 2 倍)。None は 1 (どこも山)。
float GrainAt(GrainKind kind, float x, float y, float scale = 1.f);
// 1 押しの濃さ c (0..1) を紙の高さ g で削る。amount: 紙の目の強さ (0: 削らない・1: くぼみには入らない)。
// = c x (1 - amount + amount x clamp((g + c - 1) x 4))。濃い (c が 1 に近い) ほど、くぼみまで入る。結果は c 以下。
float GrainCoverage(float c, float g, float amount);
// 格子の点 (x, y) ごとに決まった数 (0..1。紙の目・砂目のトーンの粒)。
float CellHash(int x, int y);

}  // namespace rm::paint
