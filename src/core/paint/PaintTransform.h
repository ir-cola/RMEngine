#pragma once
// 変形: 選んだ範囲の中身 (選んでいなければレイヤーの描いてある所) を、枠のつまみで動かす・拡大縮小 (横と縦を別に)・回す。
// 純粋 - tests/TestPaint.cpp。設計: docs/PAINT.md 4 章。
//
//   TransformBox box = TransformBox::Of({10, 10, 50, 30});    元の四角
//   box = DragBox(box, BoxPart::Right, from, to, false);         右の辺のつまみを引く (左の辺は動かない)
//   DrawTransformed(floating, box, out);                         中身を新しい所へ (双線形でなめらかに)

#include "core/paint/Raster.h"
#include "core/paint/Selection.h"

#include <array>
#include <optional>

namespace rm::paint {

struct Pt2 {
    float x = 0, y = 0;
};

// x' = a x + c y + tx、y' = b x + d y + ty。
struct Affine {
    float a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;
    Pt2 Apply(Pt2 p) const { return {a * p.x + c * p.y + tx, b * p.x + d * p.y + ty}; }
    std::optional<Affine> Inverse() const;  // つぶれている (大きさ 0): nullopt
};

// 変形の枠: 元の四角と、新しい中心・倍率 (負: 裏返し)・角度 (ラジアン。画面で時計回り)。
struct TransformBox {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // 元の四角 (絵のピクセル)
    float cx = 0, cy = 0;                  // 新しい中心
    float sx = 1, sy = 1;
    float angle = 0;

    static TransformBox Of(IRect r);
    float Width() const { return x1 - x0; }
    float Height() const { return y1 - y0; }
    Affine Matrix() const;            // 元 → 新しい所
    std::array<Pt2, 4> Corners() const;  // 元の左上・右上・右下・左下が行く所
};

// 枠のどこを押したか。外は回す。
enum class BoxPart : uint8_t { None, Inside, Rotate, Left, Right, Top, Bottom, TopLeft, TopRight, BottomRight, BottomLeft };
// `p` (絵のピクセル) に一番近いつまみ (半径 `handle` の中)、無ければ中 / 外 (回す)。
BoxPart HitBox(const TransformBox& b, Pt2 p, float handle);
// つまみを `from` から `to` へ引いたあとの枠。辺と角は向かいの辺・角が動かない。shift: 角と辺は縦横の比を保つ・
// 回すは 15 度ごと。中: 動かす。
TransformBox DragBox(const TransformBox& start, BoxPart part, Pt2 from, Pt2 to, bool shift);

// 双線形で 1 点を読む (ピクセルの中心が x + 0.5。外は透明。乗算済みアルファで混ぜて、ストレートアルファで返す)。
Rgba8 SampleBilinear(const Raster& r, float x, float y);
// `floating` (元の四角の左上が (0, 0) の絵) を枠のとおりに `out` の上に重ねる。変わった所の四角を返す。
IRect DrawTransformed(const Raster& floating, const TransformBox& b, Raster& out);
// 動かす物を持ち上げる: `r` の中の `layer` x マスク (選んでいない: 全部) を `floating` (r の大きさ) へ、`layer` の
// その分を消す (透明度 x (1 - マスク))。
Raster LiftOut(Raster& layer, const SelectionMask* sel, IRect r);
// 透明でないピクセルを囲む四角 (全部透明: 空)。
IRect OpaqueBounds(const Raster& r);
// 範囲のマスクも同じ枠で動かす (中身と一緒に範囲も付いていく)。
SelectionMask TransformMask(const SelectionMask& sel, const TransformBox& b);

}  // namespace rm::paint
