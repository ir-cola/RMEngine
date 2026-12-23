#pragma once
// 漫画のトーン (網点・線・十字・砂目。docs/PAINT.md 7 章・NEXT_DESIGN 17-d)。純粋 - tests/TestPaint.cpp。
// トーンのレイヤーは普通の絵 (ペン・消しゴム・塗りつぶし・グラデーションでそのまま描ける) で、見せるときにここで
// 網点にする。網点の濃さ = 描いた濃さ (ToneDarkness: 黒 = 1・透明や白 = 0) x レイヤーの「濃さ」
// (2026-12-20 ユーザー: 「描いた濃さ x 欄」。黒で塗れば欄の濃さ、グラデーションで塗ればグラデーションのトーン)。
// 網点の間隔はピクセル (period)。線数 (lpi) で決めるときは HalftonePeriod(絵の dpi, lpi)。
// 網点はいつも同じ所に出る (絵の (0, 0) が基準) ので、何度描き直しても、隣どうしの塗りでも点がそろう。

#include "core/paint/Raster.h"

#include <cstdint>

namespace rm::paint {

enum class HalftoneKind : uint8_t {
    Dot,     // 網点 (丸。50% を越えると白い丸の穴になる)
    Square,  // 網点 (四角。角度 45 度でひし形)
    Line,    // 平行な線 (濃いほど太い)
    Cross,   // 十字 (縦横の線)
    Sand,    // 砂目 (ばらばらの点)
};

inline constexpr float kMinHalftonePeriod = 2.f;  // これより細かい網点は作らない (ピクセルより細かくてつぶれる)

struct ToneStyle {
    HalftoneKind kind = HalftoneKind::Dot;
    float period = 6.f;    // 網点の間隔 (絵のピクセル。kMinHalftonePeriod 以上にして使う)
    float angle = 45.f;    // 網点の並びの角度 (度。砂目は使わない)
    float density = 0.3f;  // レイヤーの濃さ (0..1。描いた濃さに掛ける)
    Rgba8 ink{0, 0, 0, 255};  // 網点の色
};

// 線数 (lpi) と絵の解像度 (dpi) から網点の間隔 (ピクセル) = dpi / lpi (kMinHalftonePeriod 以上)。
float HalftonePeriod(float dpi, float lpi);
// 描いた濃さ (0..1) = 不透明度 x (1 - 明るさ)。黒 = 1・白や透明 = 0。
float ToneDarkness(Rgba8 p);
// 絵の点 (x, y) (ピクセルの中心なら +0.5) のインクの量 (0..1)。density: その所の網点の濃さ (0..1)。
// 縁は 1 ピクセルでなめらかにする。広い所の平均は density に近い (テストで確かめる)。
float HalftoneInk(HalftoneKind kind, float period, float angle, float x, float y, float density);
// トーンのレイヤーの 1 点の見え方 (src: レイヤーの絵の色。ink の色で、不透明度 = インクの量)。
Rgba8 TonePixel(const ToneStyle& style, Rgba8 src, int x, int y);
// トーンのレイヤー `src` を網点にして `dst` の `r` に重ねる (CompositeOver の網点版。大きさが違えば何もしない)。
void ToneOver(Raster& dst, const Raster& src, const ToneStyle& style, float opacity, IRect r);
// トーンのレイヤーを網点にした絵 (下のレイヤーと結合・書き出しで、普通の絵にするとき)。
Raster ToneRaster(const Raster& src, const ToneStyle& style);

}  // namespace rm::paint
