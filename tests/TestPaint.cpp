// 絵のピクセルの計算 (core/paint/Raster・Stroke。docs/PAINT.md): 合成・筆の 1 押し・1 本の中で濃くならない・
// 消しゴム・透明の所を守る・Undo のタイル・塗りつぶし・図形・反転・HSV・筆の間隔。

#include "Test.h"

#include "core/paint/Adjust.h"
#include "core/paint/Gradient.h"
#include "core/paint/Halftone.h"
#include "core/paint/Hsv.h"
#include "core/paint/Selection.h"
#include "core/paint/PaintTransform.h"
#include "core/paint/PressureCurve.h"
#include "core/paint/Raster.h"
#include "core/paint/Stroke.h"
#include "core/paint/StrokeFilters.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

using namespace rm::paint;

RM_TEST(PaintOverStraightAlpha) {
    // 不透明な上は上の色。半分の赤を白の上 → 薄い赤。透明の上 → そのまま。
    CHECK((Over({255, 255, 255, 255}, {10, 20, 30, 255}) == Rgba8{10, 20, 30, 255}));
    const Rgba8 half = Over({255, 255, 255, 255}, {255, 0, 0, 255}, 0.5f);
    CHECK(half.r == 255 && half.g == 128 && half.b == 128 && half.a == 255);
    CHECK((Over({}, {255, 0, 0, 128}) == Rgba8{255, 0, 0, 128}));
    CHECK((Over({1, 2, 3, 4}, {255, 0, 0, 255}, 0.f) == Rgba8{1, 2, 3, 4}));
}

RM_TEST(PaintDabCoversCircleAndStaysInside) {
    Raster r(32, 32);
    MaskedPaint p;
    p.Begin(&r, {.color = {255, 0, 0, 255}});
    p.Dab(16, 16, 4, 1, 1);
    CHECK(r.At(16, 16).a == 255);
    CHECK(r.At(16, 16).r == 255);
    CHECK(r.At(16, 25).a == 0);  // 半径の外
    CHECK(r.At(0, 0).a == 0);
    const IRect d = p.TakeDirty();
    CHECK(!d.Empty() && d.x0 <= 12 && d.x1 >= 20);
    CHECK(p.TakeDirty().Empty());
    // 絵の端からはみ出しても落ちない。
    p.Dab(-3, 31, 6, 1, 1);
    CHECK(r.At(0, 31).a == 255);
}

RM_TEST(PaintStrokeDoesNotBuildUpWithinOneStroke) {
    // 不透明度 50% の筆で同じ所を何度押しても 50% のまま (マスクは大きい方)。
    Raster r(16, 16);
    MaskedPaint p;
    p.Begin(&r, {.color = {0, 0, 255, 255}, .opacity = 0.5f});
    for (int i = 0; i < 5; ++i) p.Dab(8, 8, 3, 1, 1);
    CHECK(r.At(8, 8).a == 128);
    p.End();
    // 2 本目は重なる (別のストローク)。
    p.Begin(&r, {.color = {0, 0, 255, 255}, .opacity = 0.5f});
    p.Dab(8, 8, 3, 1, 1);
    p.End();
    CHECK(r.At(8, 8).a >= 191 && r.At(8, 8).a <= 192);  // 0.5 + 0.5 x 0.5 = 0.75
}

RM_TEST(PaintDensityBuildsUpToTheOpacity) {
    // 濃度 (flow) 30%・不透明度 50%: 1 回目は薄く、同じ所をこするほど濃くなり、50% で止まる。
    Raster r(16, 16);
    MaskedPaint p;
    p.Begin(&r, {.color = {0, 0, 255, 255}, .opacity = 0.5f, .flow = 0.3f});
    p.Dab(8, 8, 3, 1, 1);
    const int first = r.At(8, 8).a;
    CHECK(first >= 37 && first <= 39);  // 0.3 x 0.5 = 0.15
    p.Dab(8, 8, 3, 1, 1);
    const int second = r.At(8, 8).a;
    CHECK(second > first);
    for (int i = 0; i < 200; ++i) p.Dab(8, 8, 3, 1, 1);
    CHECK(r.At(8, 8).a == 128);  // 不透明度で止まる (越えない)
    p.End();
    // 濃度 1 は前と同じ (重ねても濃くならない)。
    Raster q(16, 16);
    p.Begin(&q, {.color = {0, 0, 255, 255}, .opacity = 0.5f, .flow = 1.f});
    p.Dab(8, 8, 3, 1, 1);
    p.Dab(8, 8, 3, 1, 1);
    CHECK(q.At(8, 8).a == 128);
    p.End();
    // 消しゴムも: 濃度 50% で 1 回は半分ほど、こすると全部消える。
    Raster e(16, 16, {10, 20, 30, 255});
    p.Begin(&e, {.erase = true, .flow = 0.5f});
    p.Dab(8, 8, 3, 1, 1);
    CHECK(e.At(8, 8).a >= 126 && e.At(8, 8).a <= 129);
    for (int i = 0; i < 100; ++i) p.Dab(8, 8, 3, 1, 1);
    CHECK(e.At(8, 8).a == 0);
    p.End();
}

RM_TEST(PaintDabFlowMatchesOnePassDensity) {
    CHECK(DabFlow(1.f, 0.1f) == 1.f);
    CHECK(DabFlow(0.f, 0.1f) == 0.f);
    // 1 / spacing 回重ねると、ちょうど「濃度」になる。
    for (const float spacing : {0.05f, 0.1f, 0.25f}) {
        const float f = DabFlow(0.3f, spacing);
        float m = 0;
        for (int i = 0; i < static_cast<int>(std::round(1.f / spacing)); ++i) m += (1.f - m) * f;
        CHECK(std::fabs(m - 0.3f) < 1e-3f);
    }
}

// --- 線の補正 (E) ---

RM_TEST(PaintStabilizerSmoothsAndCatchesUp) {
    CHECK(StabilizerFilter::Weight(0) == 1.f);
    CHECK(StabilizerFilter::Weight(100) < StabilizerFilter::Weight(10));
    // 強さ 0: そのまま。
    StabilizerFilter none(0);
    std::vector<StrokePoint> out;
    none.Begin();
    none.Add({0, 0}, out);
    none.Add({10, 0}, out);
    CHECK(out.size() == 2 && out[1].x == 10.f);
    // ぎざぎざ (上下に 4 ずつ) の線: 強いほど、となりの点との上下のとびが小さい。
    auto swing = [](int strength) {
        StabilizerFilter f(strength);
        std::vector<StrokePoint> o;
        f.Begin();
        for (int i = 0; i < 60; ++i) f.Add({static_cast<float>(i) * 2.f, (i % 2) ? 4.f : -4.f}, o);
        float jump = 0;
        for (size_t i = 30; i < o.size(); ++i) jump = std::max(jump, std::fabs(o[i].y - o[i - 1].y));
        return jump;
    };
    CHECK(swing(0) == 8.f);
    CHECK(swing(20) < 2.f);
    CHECK(swing(80) < swing(20));
    // 離すと最後のペンの所まで追いつく。
    StabilizerFilter f(50);
    out.clear();
    f.Begin();
    f.Add({0, 0}, out);
    f.Add({100, 0}, out);
    CHECK(out.back().x < 50.f);  // 遅れている
    f.Finish(out);
    CHECK(std::fabs(out.back().x - 100.f) < 1e-3f);
}

RM_TEST(PaintStringFilterPullsBrush) {
    StringFilter f(10);
    std::vector<StrokePoint> out;
    f.Begin();
    f.Add({0, 0}, out);
    CHECK(out.size() == 1);
    f.Add({6, 0}, out);  // 紐がたるんでいる: 筆は動かない
    CHECK(out.size() == 1 && f.Brush().x == 0.f && f.Pointer().x == 6.f);
    f.Add({25, 0}, out);  // 張った: 筆はペンから 10 の所へ
    CHECK(out.size() == 2 && std::fabs(out.back().x - 15.f) < 1e-4f);
    f.Add({25, 30}, out);  // 向きを変えても、筆とペンの間は 10
    const float dx = 25.f - out.back().x, dy = 30.f - out.back().y;
    CHECK(std::fabs(std::sqrt(dx * dx + dy * dy) - 10.f) < 1e-3f);
}

RM_TEST(PaintTaperThinsBothEnds) {
    CHECK(TaperFilter::Amount(0, 20) == 0.f);
    CHECK(TaperFilter::Amount(20, 20) == 1.f);
    CHECK(TaperFilter::Amount(10, 20) == 0.75f);
    CHECK(TaperFilter::Amount(5, 0) == 1.f);
    TaperFilter f(20);
    std::vector<StrokePoint> out;
    f.Begin();
    for (int i = 0; i <= 100; ++i) f.Add({static_cast<float>(i), 0}, out);
    CHECK(out.size() == 81);  // 終わりから 20 の中はまだ出さない
    f.Finish(out);
    CHECK(out.size() == 101);
    CHECK(out.front().taper == 0.f && out.back().taper == 0.f);
    CHECK(out[50].taper == 1.f);
    CHECK(out[10].taper > 0.f && out[10].taper < 1.f && out[90].taper > 0.f && out[90].taper < 1.f);
    // 筆圧はそのまま (太さの割合は別に持つ)。
    CHECK(out[50].pressure == 1.f);
    // 半径に掛かる。
    StrokeShape s;
    s.size = 10;
    CHECK(DabRadius(s, 1.f, 0.5f) == 2.5f);
}

RM_TEST(PaintFilterChainAndAfterSmoothing) {
    FilterChain chain;
    chain.Push(std::make_unique<StabilizerFilter>(30));
    chain.Push(std::make_unique<TaperFilter>(10.f));
    std::vector<StrokePoint> out;
    chain.Begin();
    for (int i = 0; i <= 50; ++i) chain.Add({static_cast<float>(i), 0}, out);
    chain.Finish(out);
    // 手ぶれ補正の追いつく分も入り抜きを通り、最後は細く、最後のペンの所で終わる。
    CHECK(!out.empty() && out.back().taper == 0.f && std::fabs(out.back().x - 50.f) < 1e-3f);
    // 後補正: 両端はそのまま、ぎざぎざは小さくなる。
    std::vector<StrokePoint> zig;
    for (int i = 0; i <= 40; ++i) zig.push_back({static_cast<float>(i) * 2.f, (i % 2) ? 3.f : -3.f});
    CHECK(SmoothStroke(zig, 0).size() == zig.size());
    const auto sm = SmoothStroke(zig, 30);
    CHECK(sm.front().x == zig.front().x && sm.front().y == zig.front().y);
    CHECK(sm.back().x == zig.back().x && sm.back().y == zig.back().y);
    float worst = 0;
    for (size_t i = sm.size() / 4; i < sm.size() * 3 / 4; ++i) worst = std::max(worst, std::fabs(sm[i].y));
    CHECK(worst < 1.f);
}

// --- 図形 7 つ (F) ---

RM_TEST(PaintShapeOutlinesAndAspect) {
    auto side = [](const StrokePoint& a, const StrokePoint& b) { return std::hypot(b.x - a.x, b.y - a.y); };
    // 縦横比を保つ: 大きい方に合わせ、向きはドラッグのまま。
    float x1 = 30, y1 = -10;
    FitAspect(0, 0, x1, y1, 1.f);
    CHECK(x1 == 30.f && y1 == -30.f);
    x1 = 10, y1 = 50;
    FitAspect(0, 0, x1, y1, 2.f);
    CHECK(x1 == 100.f && y1 == 50.f);
    // 正三角形: 比を合わせた箱で 3 辺が同じ・頂点が上の真ん中。
    x1 = 100, y1 = 1;
    FitAspect(0, 0, x1, y1, kRegularTriangleAspect);
    const auto tri = TriangleOutline(0, 0, x1, y1);
    CHECK(tri.size() == 3 && tri[0].y == 0.f && std::fabs(tri[0].x - 50.f) < 1e-3f);
    CHECK(std::fabs(side(tri[0], tri[1]) - 100.f) < 1e-2f && std::fabs(side(tri[1], tri[2]) - 100.f) < 1e-2f &&
          std::fabs(side(tri[2], tri[0]) - 100.f) < 1e-2f);
    // 三角形 (二等辺): 逆向きにドラッグしても頂点は上。
    const auto iso = TriangleOutline(40, 90, 0, 10);
    CHECK(iso[0].x == 20.f && iso[0].y == 10.f && iso[1].y == 90.f && iso[2].y == 90.f);
    // 正五角形: 比を合わせた箱で 5 辺が同じ・頂点が上・箱にぴったり。
    x1 = 200, y1 = 1;
    FitAspect(0, 0, x1, y1, kPentagonAspect);
    const auto pen = PentagonOutline(0, 0, x1, y1);
    CHECK(pen.size() == 5 && std::fabs(pen[0].x - 100.f) < 1e-3f && std::fabs(pen[0].y) < 1e-3f);
    for (int i = 0; i < 5; ++i) CHECK(std::fabs(side(pen[i], pen[(i + 1) % 5]) - side(pen[0], pen[1])) < 1e-2f);
    float l = 1e9f, r = -1e9f, b = -1e9f;
    for (const StrokePoint& q : pen) l = std::min(l, q.x), r = std::max(r, q.x), b = std::max(b, q.y);
    CHECK(std::fabs(l) < 1e-3f && std::fabs(r - x1) < 1e-2f && std::fabs(b - y1) < 1e-2f);
}

RM_TEST(PaintFillPolygonAntialiased) {
    // 三角形 (0,0)-(20,0)-(0,20) を塗る: 中は濃く、外は空、斜めの縁は半分ほど。面積は 200 ピクセルくらい。
    Raster r(32, 32);
    MaskedPaint p;
    p.Begin(&r, {.color = {255, 0, 0, 255}});
    p.FillPolygon({0, 0, 20, 0, 0, 20});
    CHECK(r.At(2, 2).a == 255);
    CHECK(r.At(15, 15).a == 0);
    const int edge = r.At(9, 10).a;  // (斜めの線の上)
    CHECK(edge > 40 && edge < 220);
    double sum = 0;
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) sum += r.At(x, y).a / 255.0;
    }
    CHECK(std::fabs(sum - 200.0) < 6.0);
    p.End();
}

// --- 範囲選択 (H) ---

RM_TEST(PaintSelectionMasks) {
    // 四角: ピクセルの境目に合わせる。大きさ 0: 空。
    SelectionMask r = RectMask(10, 10, 2.2f, 3.4f, 5.6f, 7.0f);
    CHECK(r.w == 10 && r.v.size() == 100);
    CHECK(r.At(2, 3) == 255 && r.At(5, 6) == 255 && r.At(6, 6) == 0 && r.At(2, 7) == 0 && r.At(1, 3) == 0);
    CHECK((MaskBounds(r) == IRect{2, 3, 6, 7}));
    CHECK(RectMask(10, 10, 4, 4, 4.2f, 8).Empty());
    // 投げ縄の三角: 中は 255、外は 0、斜めの縁は間の値 (なめらか)。
    const float tri[] = {0, 0, 10, 0, 0, 10};
    const SelectionMask t = PolygonMask(10, 10, tri);
    CHECK(t.At(1, 1) == 255 && t.At(9, 9) == 0);
    bool soft = false;
    for (uint8_t a : t.v) soft = soft || (a > 0 && a < 255);
    CHECK(soft);
    // 足す・減らす・新しく。全部 0 になったら空。
    SelectionMask sel = r;
    Combine(sel, RectMask(10, 10, 6, 3, 8, 7), SelectOp::Add);
    CHECK(sel.At(7, 4) == 255 && sel.At(3, 4) == 255);
    Combine(sel, RectMask(10, 10, 0, 0, 4, 10), SelectOp::Subtract);
    CHECK(sel.At(3, 4) == 0 && sel.At(4, 4) == 255);
    Combine(sel, AllMask(10, 10), SelectOp::Subtract);
    CHECK(sel.Empty());
    Combine(sel, RectMask(10, 10, 0, 0, 1, 1), SelectOp::Subtract);  // (空から減らす: 空のまま)
    CHECK(sel.Empty());
    Combine(sel, RectMask(10, 10, 0, 0, 1, 1), SelectOp::Add);       // (空に足す: それだけ)
    CHECK(sel.At(0, 0) == 255 && sel.At(1, 0) == 0);
    Combine(sel, {}, SelectOp::Replace);                             // (何も囲まないクリック: 解除)
    CHECK(sel.Empty());
    // 反転: 空 → 全部 → 空。
    InvertMask(sel, 4, 3);
    CHECK(sel.v.size() == 12 && sel.At(3, 2) == 255);
    InvertMask(sel, 4, 3);
    CHECK(sel.Empty());
}

RM_TEST(PaintSelectionOutlineAndClear) {
    // 2 x 2 の四角の縁: 上下の横線 2 本と左右の縦線 2 本 (続く所は 1 本)。
    const SelectionMask m = RectMask(5, 5, 1, 1, 3, 3);
    const std::vector<float> o = MaskOutline(m);
    CHECK(o.size() == 16);
    CHECK(o[0] == 1 && o[1] == 1 && o[2] == 3 && o[3] == 1);  // 上の線 (1,1)-(3,1)
    float len = 0;
    for (size_t i = 0; i < o.size(); i += 4) len += std::fabs(o[i + 2] - o[i]) + std::fabs(o[i + 3] - o[i + 1]);
    CHECK(len == 8.f);
    CHECK(MaskOutline({}).empty());
    // 中を消す: 範囲の中だけ透明に。
    Raster r(5, 5, {10, 20, 30, 255});
    ClearInside(r, m, r.Bounds());
    CHECK(r.At(1, 1).a == 0 && r.At(2, 2).a == 0 && r.At(0, 0).a == 255 && r.At(3, 3).a == 255);
    CHECK(r.At(1, 1).r == 10);  // (色は残す: 透明度だけ)
}

RM_TEST(PaintClipToSelection) {
    // 範囲 (clip) の外には描かない。
    Raster layer(8, 8);
    const SelectionMask sel = RectMask(8, 8, 0, 0, 4, 8);
    MaskedPaint p;
    MaskedPaint::Paint how;
    how.color = {255, 0, 0, 255};
    how.clip = &sel.v;
    p.Begin(&layer, how);
    p.FillRect(0, 0, 8, 8);
    p.End();
    CHECK(layer.At(1, 1).a == 255 && layer.At(3, 7).a == 255);
    CHECK(layer.At(4, 1).a == 0 && layer.At(7, 7).a == 0);
    // 多角形の覆う割合: 中 1・外 0・縁は間。
    const float sq[] = {0, 0, 2, 0, 2, 2, 0, 2};
    CHECK(PolygonPixelCoverage(sq, 0, 0) == 1.f && PolygonPixelCoverage(sq, 3, 0) == 0.f);
    const float half[] = {0, 0, 1, 0, 0, 1};
    const float c = PolygonPixelCoverage(half, 0, 0);
    CHECK(c > 0.3f && c < 0.7f);
}

// --- 範囲を広げる・狭める (I) ---

RM_TEST(PaintSelectionGrowShrink) {
    // 距離変換: seed までの距離の 2 乗。
    std::vector<uint8_t> seed(5 * 1, 0);
    seed[0] = 1;
    const std::vector<float> d = SquaredDistanceTo(5, 1, seed);
    CHECK(d[0] == 0.f && d[1] == 1.f && d[4] == 16.f);
    std::vector<uint8_t> seed2(3 * 3, 0);
    seed2[4] = 1;
    CHECK(SquaredDistanceTo(3, 3, seed2)[0] == 2.f);
    CHECK(SquaredDistanceTo(2, 2, std::vector<uint8_t>(4, 0))[0] >= 1e19f);  // (seed が無い)
    // 広げる 3: 横にちょうど 3 ピクセル。角は丸く、なめらか (間の値がある)。
    SelectionMask m = RectMask(30, 30, 10, 10, 20, 20);
    GrowMask(m, 3);
    CHECK(m.At(7, 15) == 255 && m.At(6, 15) == 0 && m.At(22, 15) == 255 && m.At(23, 15) == 0);
    CHECK(m.At(8, 8) == 255 && m.At(7, 7) == 0);
    CHECK(m.At(7, 8) > 0 && m.At(7, 8) < 255);
    // 狭める 3: 元の四角から 3 ピクセル内側。
    SelectionMask s = RectMask(30, 30, 10, 10, 20, 20);
    GrowMask(s, -3);
    CHECK(s.At(12, 15) == 0 && s.At(13, 15) == 255 && s.At(16, 15) == 255 && s.At(17, 15) == 0);
    // 狭めすぎ: 空。全部を選んでいれば狭めても変わらない (絵の端は外として数えない)。
    SelectionMask t = RectMask(30, 30, 10, 10, 14, 14);
    GrowMask(t, -5);
    CHECK(t.Empty());
    SelectionMask all = AllMask(8, 8);
    GrowMask(all, -2);
    CHECK(all.v == AllMask(8, 8).v);
    SelectionMask none;
    GrowMask(none, 4);
    CHECK(none.Empty());
}

// --- 色を変える (K) ---

RM_TEST(PaintAdjustColors) {
    // 色相 120 度: 赤 → 緑。180 度: 赤 → シアン。透明度はそのまま。
    const Rgba8 red{255, 0, 0, 200};
    CHECK((ShiftHsv(red, {120, 0, 0}) == Rgba8{0, 255, 0, 200}));
    CHECK((ShiftHsv(red, {-180, 0, 0}) == Rgba8{0, 255, 255, 200}));
    // 彩度 -100: 灰色 (明度は保つ)。明度 -100: 黒。+100: 一番明るい。
    const Rgba8 gray = ShiftHsv({200, 100, 50, 255}, {0, -100, 0});
    CHECK(gray.r == 200 && gray.g == 200 && gray.b == 200);
    CHECK((ShiftHsv(red, {0, 0, -100}) == Rgba8{0, 0, 0, 200}));
    CHECK(ShiftHsv({100, 50, 50, 255}, {0, 0, 100}).r == 255);
    CHECK((ShiftHsv({12, 34, 56, 78}, {}) == Rgba8{12, 34, 56, 78}));  // (0 は何もしない)
    // 明るさ・コントラスト: 0 は何もしない。明るさ +100 で白、コントラスト -100 で灰色、+100 で 2 値に近い。
    const Rgba8 mid{100, 128, 160, 90};
    CHECK((BrightnessContrast(mid, 0, 0) == mid));
    CHECK((BrightnessContrast(mid, 100, 0) == Rgba8{255, 255, 255, 90}));
    const Rgba8 flat = BrightnessContrast(mid, 0, -100);
    CHECK(flat.r == 128 && flat.b == 128 && flat.a == 90);
    const Rgba8 hard = BrightnessContrast(mid, 0, 100);
    CHECK(hard.r == 0 && hard.b == 255);
    // 反転・描く色に塗り替える: 透明度はそのまま。
    CHECK((InvertRgb({10, 20, 30, 40}) == Rgba8{245, 235, 225, 40}));
    CHECK((Recolor({10, 20, 30, 40}, {1, 2, 3, 255}) == Rgba8{1, 2, 3, 40}));
    // 範囲の中だけ・マスクの濃さで混ぜる・透明なピクセルは変えない。
    Raster layer(4, 1, {255, 0, 0, 255});
    layer.Set(3, 0, {});
    std::vector<uint8_t> clip{255, 128, 0, 255};
    AdjustColors(layer, layer, &clip, layer.Bounds(), InvertRgb);
    CHECK((layer.At(0, 0) == Rgba8{0, 255, 255, 255}));
    CHECK(layer.At(1, 0).r > 110 && layer.At(1, 0).r < 145 && layer.At(1, 0).a == 255);
    CHECK((layer.At(2, 0) == Rgba8{255, 0, 0, 255}));
    CHECK((layer.At(3, 0) == Rgba8{}));
}

// --- 変形 (J) ---

RM_TEST(PaintTransformBoxMath) {
    // 何もしない枠: 元の四角の角はそのまま。逆の行列で戻る。
    TransformBox b = TransformBox::Of({10, 20, 50, 40});
    auto k = b.Corners();
    CHECK(k[0].x == 10.f && k[0].y == 20.f && k[2].x == 50.f && k[2].y == 40.f);
    b.angle = 0.7f, b.sx = 1.5f, b.sy = -0.5f, b.cx = 3, b.cy = 4;
    const Affine m = b.Matrix();
    const Pt2 p = m.Apply({17, 33});
    const Pt2 back = m.Inverse()->Apply(p);
    CHECK(std::fabs(back.x - 17) < 1e-3f && std::fabs(back.y - 33) < 1e-3f);
    const Affine flat{0, 0, 0, 0, 1, 1};
    CHECK(!flat.Inverse());
    // 右の辺を 40 右へ: 横が 2 倍、左の辺は動かない。
    const TransformBox s = TransformBox::Of({10, 20, 50, 40});
    TransformBox r = DragBox(s, BoxPart::Right, {50, 30}, {90, 30}, false);
    CHECK(std::fabs(r.sx - 2.f) < 1e-5f && r.sy == 1.f);
    CHECK(std::fabs(r.Corners()[0].x - 10.f) < 1e-4f && std::fabs(r.Corners()[1].x - 90.f) < 1e-4f);
    // 左の辺を右の辺より右へ: 裏返し (倍率が負)。
    CHECK(DragBox(s, BoxPart::Left, {10, 30}, {70, 30}, false).sx < 0);
    // 右下の角 + Shift: 縦横の比を保つ (大きく変わった方に合わせる)。左上は動かない。
    TransformBox c = DragBox(s, BoxPart::BottomRight, {50, 40}, {90, 45}, true);
    CHECK(std::fabs(c.sx - 2.f) < 1e-5f && std::fabs(c.sy - 2.f) < 1e-5f);
    CHECK(std::fabs(c.Corners()[0].x - 10.f) < 1e-4f && std::fabs(c.Corners()[0].y - 20.f) < 1e-4f);
    // 中を引く: 動かすだけ。外を引く: 回す (Shift で 15 度ごと)。
    TransformBox mv = DragBox(s, BoxPart::Inside, {30, 30}, {35, 27}, false);
    CHECK(mv.cx == 35.f && mv.cy == 27.f && mv.sx == 1.f);
    TransformBox rot = DragBox(s, BoxPart::Rotate, {60, 30}, {30, 60}, false);  // (中心 (30, 30) の右から下へ: 90 度)
    CHECK(std::fabs(rot.angle - 1.5707963f) < 1e-4f);
    TransformBox snap = DragBox(s, BoxPart::Rotate, {60, 30}, {60, 33}, true);  // (約 5.7 度 → 0 度)
    CHECK(snap.angle == 0.f);
    TransformBox snap2 = DragBox(s, BoxPart::Rotate, {60, 30}, {60, 42}, true);  // (約 21.8 度 → 15 度)
    CHECK(std::fabs(snap2.angle - 0.2617994f) < 1e-4f);
    // 押した所: つまみ・中・外。
    CHECK(HitBox(s, {50, 30}, 4) == BoxPart::Right);
    CHECK(HitBox(s, {11, 21}, 4) == BoxPart::TopLeft);
    CHECK(HitBox(s, {30, 30}, 4) == BoxPart::Inside);
    CHECK(HitBox(s, {200, 200}, 4) == BoxPart::Rotate);
}

RM_TEST(PaintTransformPixels) {
    // 持ち上げる: 範囲の中だけ動かす物に、元のレイヤーからは消える。
    Raster layer(8, 8);
    layer.Set(2, 2, {255, 0, 0, 255});
    layer.Set(6, 6, {0, 0, 255, 255});
    CHECK((OpaqueBounds(layer) == IRect{2, 2, 7, 7}));
    CHECK(OpaqueBounds(Raster(4, 4)).Empty());
    const SelectionMask sel = RectMask(8, 8, 0, 0, 4, 4);
    Raster lifted = LiftOut(layer, &sel, MaskBounds(sel));
    CHECK(lifted.Width() == 4 && (lifted.At(2, 2) == Rgba8{255, 0, 0, 255}));
    CHECK(layer.At(2, 2).a == 0 && layer.At(6, 6).a == 255);
    // 何もしない枠: 元と同じ所に同じ色 (双線形でもずれない)。
    Raster out(8, 8);
    const TransformBox same = TransformBox::Of({0, 0, 4, 4});
    DrawTransformed(lifted, same, out);
    CHECK((out.At(2, 2) == Rgba8{255, 0, 0, 255}) && out.At(3, 2).a == 0);
    // ちょうど 3 ピクセル右へ。
    TransformBox moved = same;
    moved.cx += 3;
    Raster out2(8, 8);
    DrawTransformed(lifted, moved, out2);
    CHECK((out2.At(5, 2) == Rgba8{255, 0, 0, 255}) && out2.At(2, 2).a == 0);
    // 2 倍: 1 ピクセルが 2 x 2 に広がる (縁はなめらかに薄くなる)。
    TransformBox big = same;
    big.sx = big.sy = 2, big.cx = 4, big.cy = 4;  // (左上 (0, 0) のまま 2 倍)
    Raster out3(8, 8);
    DrawTransformed(lifted, big, out3);
    CHECK(out3.At(4, 4).a > 0 && out3.At(5, 5).a > 0 && out3.At(4, 4).r == 255);
    // 半ピクセルずらすと、色は 2 つのピクセルに分かれる (透明と混ぜても黒ずまない)。
    TransformBox half = same;
    half.cx += 0.5f;
    Raster out4(8, 8);
    DrawTransformed(lifted, half, out4);
    CHECK(out4.At(2, 2).r == 255 && out4.At(3, 2).r == 255 && out4.At(2, 2).a > 100 && out4.At(2, 2).a < 160);
    // 90 度回す: 横の棒が縦の棒に。
    Raster bar(8, 8);
    bar.Set(1, 3, {0, 255, 0, 255}), bar.Set(2, 3, {0, 255, 0, 255}), bar.Set(3, 3, {0, 255, 0, 255});
    Raster barLifted = LiftOut(bar, nullptr, {1, 3, 4, 4});
    TransformBox turn = TransformBox::Of({1, 3, 4, 4});
    turn.angle = 1.5707963f;
    Raster out5(8, 8);
    DrawTransformed(barLifted, turn, out5);
    CHECK(out5.At(2, 2).g == 255 && out5.At(2, 3).a > 200 && out5.At(2, 4).g == 255 && out5.At(1, 3).a < 30);
    // 範囲も一緒に動く。
    const SelectionMask movedSel = TransformMask(sel, moved);
    CHECK(movedSel.At(5, 1) == 255 && movedSel.At(1, 1) == 0 && movedSel.At(3, 3) == 255);
}

// --- グラデーション (G) ---

RM_TEST(PaintGradientPositionAndColor) {
    Gradient g{GradientShape::Linear, 10, 0, 110, 0, {}};
    CHECK(GradientT(g, 0, 50) == 0.f);
    CHECK(GradientT(g, 60, 99) == 0.5f);  // (向きに直角な所は同じ)
    CHECK(GradientT(g, 500, 0) == 1.f);
    g.shape = GradientShape::Radial;
    CHECK(GradientT(g, 10, 50) == 0.5f);  // (中心から半径 100 の半分)
    Gradient same{GradientShape::Linear, 5, 5, 5, 5, {}};
    CHECK(GradientT(same, 0, 0) == 1.f);
    // 色: 端より外は端の色、真ん中は間。透明へは色を保ったまま透明度だけ下がる (黒ずまない)。
    const std::vector<GradientStop> rb{{1.f, 0, 0, 1, 1}, {0.f, 1, 0, 0, 1}};  // (順番がばらばらでもよい)
    const GradientStop mid = GradientColor(rb, 0.5f);
    CHECK(std::fabs(mid.r - 0.5f) < 1e-5f && std::fabs(mid.b - 0.5f) < 1e-5f && mid.a == 1.f);
    CHECK(GradientColor(rb, -1.f).r == 1.f && GradientColor(rb, 2.f).b == 1.f);
    const std::vector<GradientStop> fade{{0.f, 1, 0, 0, 1}, {1.f, 1, 0, 0, 0}};
    const GradientStop f = GradientColor(fade, 0.75f);
    CHECK(f.r == 1.f && std::fabs(f.a - 0.25f) < 1e-5f);
    const std::vector<GradientStop> three{{0.f, 1, 0, 0, 1}, {0.5f, 0, 1, 0, 1}, {1.f, 0, 0, 1, 1}};
    CHECK(GradientColor(three, 0.5f).g == 1.f && GradientColor(three, 0.25f).r == 0.5f);
    CHECK(GradientColor({}, 0.5f).a == 0.f);
}

RM_TEST(PaintDrawGradientOverLayer) {
    // 白 → 透明 を透明なレイヤーに: 左は白い、右は透明。
    const Raster empty(10, 1);
    Raster out(10, 1);
    const Gradient g{GradientShape::Linear, 0, 0, 10, 0, {{0, 1, 1, 1, 1}, {1, 1, 1, 1, 0}}};
    DrawGradient(empty, out, g, 1.f, false, nullptr, out.Bounds());
    CHECK(out.At(0, 0).a > 230 && out.At(0, 0).r == 255);
    CHECK(out.At(9, 0).a < 25);
    // 不透明度 50%: 半分の濃さ。
    DrawGradient(empty, out, g, 0.5f, false, nullptr, out.Bounds());
    CHECK(out.At(0, 0).a > 115 && out.At(0, 0).a < 125);
    // 透明の所を守る: 透明なピクセルは透明のまま、描いてある所は色だけ変わる。
    Raster half(10, 1);
    half.Set(0, 0, {0, 0, 0, 255});
    const Gradient red{GradientShape::Linear, 0, 0, 10, 0, {{0, 1, 0, 0, 1}, {1, 1, 0, 0, 1}}};
    Raster o2(10, 1);
    DrawGradient(half, o2, red, 1.f, true, nullptr, o2.Bounds());
    CHECK((o2.At(0, 0) == Rgba8{255, 0, 0, 255}));
    CHECK(o2.At(5, 0).a == 0);
    // 範囲 (clip) の外は変わらない。
    std::vector<uint8_t> clip(10, 0);
    clip[2] = 255;
    Raster o3(10, 1);
    DrawGradient(empty, o3, red, 1.f, false, &clip, o3.Bounds());
    CHECK(o3.At(2, 0).a == 255 && o3.At(3, 0).a == 0);
}

RM_TEST(PaintEraseAndLockAlpha) {
    Raster r(8, 8, {10, 20, 30, 255});
    r.Set(0, 0, {0, 0, 0, 0});
    MaskedPaint p;
    p.Begin(&r, {.erase = true});
    p.Dab(4, 4, 2, 1, 1);
    CHECK(r.At(4, 4).a == 0);
    CHECK(r.At(7, 7).a == 255);
    p.End();
    // 透明の所を守る: 色だけ変わり、透明な所は透明のまま。
    Raster s(8, 8, {0, 0, 0, 255});
    s.Set(1, 1, {0, 0, 0, 0});
    p.Begin(&s, {.color = {255, 255, 255, 255}, .lockAlpha = true});
    p.FillRect(0, 0, 8, 8);
    p.End();
    CHECK((s.At(5, 5) == Rgba8{255, 255, 255, 255}));
    CHECK(s.At(1, 1).a == 0);
}

RM_TEST(PaintTileEditUndoRedo) {
    Raster r(200, 100, {1, 2, 3, 255});
    const Raster before = r;
    MaskedPaint p;
    p.Begin(&r, {.color = {200, 0, 0, 255}});
    p.Dab(130, 50, 10, 1, 1);  // タイル (2, 0) と (1, 0) の境目あたり
    const Raster after = r;
    const TileEdit e = p.End();
    CHECK(!e.Empty());
    CHECK(e.tiles.size() <= 4);
    CHECK(e.Bytes() > 0);
    e.Apply(r, false);
    CHECK(r == before);
    e.Apply(r, true);
    CHECK(r == after);
    // 何も変えないストロークは空。
    p.Begin(&r, {.color = {0, 0, 0, 255}, .opacity = 0.f});
    p.Dab(10, 10, 5, 1, 1);
    CHECK(p.End().Empty());
    // 右と下の端のタイルは小さい (200 = 64 x 3 + 8)。
    const auto snap = SnapshotTiles(r, {190, 90, 200, 100});
    CHECK(snap.size() == 2);
    CHECK(snap[0].before.size() == static_cast<size_t>(64 * 36 * 4) || snap[0].before.size() == static_cast<size_t>(8 * 36 * 4));
}

RM_TEST(PaintResetAndCancelRestore) {
    Raster r(64, 64, {9, 9, 9, 255});
    const Raster before = r;
    MaskedPaint p;
    p.Begin(&r, {.color = {255, 255, 0, 255}});
    p.FillRect(0, 0, 30, 30);
    p.Reset();  // 図形のドラッグ: 形を描き直す前に戻す
    CHECK(r == before);
    p.FillEllipse(32, 32, 10, 5);
    CHECK(r.At(32, 32).r == 255);
    CHECK(r.At(32, 40).r == 9);
    p.Cancel();
    CHECK(r == before);
    CHECK(!p.Active());
}

RM_TEST(PaintFloodMaskFillsConnectedArea) {
    // 縦の線で 2 つに分けた絵: 左から塗ると左だけ。
    Raster r(10, 10, {255, 255, 255, 255});
    for (int y = 0; y < 10; ++y) r.Set(5, y, {0, 0, 0, 255});
    IRect b;
    const auto m = FloodMask(r, 1, 1, 0, 0, &b);
    CHECK(m.size() == 100);
    CHECK(m[1 * 10 + 1] == 255 && m[9 * 10 + 4] == 255);
    CHECK(m[1 * 10 + 5] == 0 && m[1 * 10 + 7] == 0);
    CHECK((b == IRect{0, 0, 5, 10}));
    // 1 ピクセル広げると線にかかる。
    const auto g = FloodMask(r, 1, 1, 0, 1, &b);
    CHECK(g[1 * 10 + 5] == 255 && g[1 * 10 + 6] == 0);
    // 外は空。透明どうしは同じ色。
    CHECK(FloodMask(r, -1, 0, 0, 0, nullptr).empty());
    Raster t(4, 4);
    t.Set(2, 2, {9, 9, 9, 0});
    CHECK(FloodMask(t, 0, 0, 0, 0, nullptr)[2 * 4 + 2] == 255);
    // 許容量。
    Raster u(3, 1, {100, 100, 100, 255});
    u.Set(2, 0, {110, 100, 100, 255});
    CHECK(FloodMask(u, 0, 0, 5, 0, nullptr)[2] == 0);
    CHECK(FloodMask(u, 0, 0, 10, 0, nullptr)[2] == 255);
    // マスクで塗る。
    MaskedPaint p;
    p.Begin(&r, {.color = {255, 0, 0, 255}});
    p.CoverMask(m, b);
    p.End();
    CHECK((r.At(0, 0) == Rgba8{255, 0, 0, 255}));
    CHECK((r.At(9, 9) == Rgba8{255, 255, 255, 255}));
}

RM_TEST(PaintFlipAndComposite) {
    Raster r(3, 2);
    r.Set(0, 0, {1, 0, 0, 255});
    FlipHorizontal(r);
    CHECK(r.At(2, 0).r == 1 && r.At(0, 0).a == 0);
    FlipVertical(r);
    CHECK(r.At(2, 1).r == 1 && r.At(2, 0).a == 0);
    Raster base(3, 2, {0, 0, 0, 255});
    CompositeOver(base, r, 1.f, base.Bounds());
    CHECK((base.At(2, 1) == Rgba8{1, 0, 0, 255}));
    CHECK((base.At(0, 0) == Rgba8{0, 0, 0, 255}));
    // Direct2D の形 (乗算済み BGRA)。
    Raster h(1, 1, {200, 100, 50, 128});
    uint8_t out[4];
    ToPremultipliedBgra(h, h.Bounds(), out, 4);
    CHECK(out[0] == 25 && out[1] == 50 && out[2] == 100 && out[3] == 128);
}

RM_TEST(PaintHsvRoundTrip) {
    float r, g, b;
    HsvToRgb({0.f, 1.f, 1.f}, r, g, b);
    CHECK(r == 1.f && g == 0.f && b == 0.f);
    HsvToRgb({1.f / 3.f, 1.f, 1.f}, r, g, b);
    CHECK(std::abs(g - 1.f) < 1e-5f && r < 1e-5f);
    const Hsv h = RgbToHsv(0.2f, 0.4f, 0.8f);
    HsvToRgb(h, r, g, b);
    CHECK(std::abs(r - 0.2f) < 1e-5f && std::abs(g - 0.4f) < 1e-5f && std::abs(b - 0.8f) < 1e-5f);
    const Hsv gray = RgbToHsv(0.5f, 0.5f, 0.5f);
    CHECK(gray.s == 0.f && gray.v == 0.5f);
}

RM_TEST(PaintSpacerEvenGapsAndPressure) {
    StrokeShape s;
    s.size = 10;  // 間隔 = 10 x 0.1 = 1 ピクセル
    StrokeSpacer sp;
    sp.Begin(s);
    std::vector<Dab> out;
    sp.Add({0, 0, 1}, out);
    CHECK(out.size() == 1);
    sp.Add({10, 0, 1}, out);
    CHECK(out.size() == 11);
    CHECK(std::abs(out.back().x - 10.f) < 1e-3f);
    // 小さく何度も動いても間隔は保つ (点の数に寄らない)。
    std::vector<Dab> fine;
    sp.Begin(s);
    for (int i = 0; i <= 100; ++i) sp.Add({i * 0.1f, 0, 1}, fine);
    CHECK(fine.size() >= 10 && fine.size() <= 11);  // (0.1 を足した端数で最後の 1 つが次に回ることがある)
    // 筆圧で太さ。筆圧 0 は minSize。
    CHECK(DabRadius(s, 1.f) == 5.f);
    CHECK(DabRadius(s, 0.5f) == 2.5f);
    s.minSize = 0.2f;
    CHECK(std::abs(DabRadius(s, 0.f) - 1.f) < 1e-5f);
    s.pressureSize = false;
    CHECK(DabRadius(s, 0.f) == 5.f);
    CHECK(DabStrength(s, 0.3f) == 1.f);
    s.pressureOpacity = true;
    CHECK(std::abs(DabStrength(s, 0.3f) - 0.3f) < 1e-5f);
    // 補正の既定はそのまま通す。
    StrokeFilter f;
    std::vector<StrokePoint> pts;
    f.Add({1, 2, 0.5f}, pts);
    f.Finish(pts);
    CHECK(pts.size() == 1 && pts[0].x == 1.f);
}

// 形のある 1 押し: 平たい筆先は向きで細い・かすれは筋で抜ける (同じ seed は同じ筋)・丸はふつうの 1 押しと同じ。
RM_TEST(PaintShapedDab) {
    auto count = [](const Raster& r) {
        int n = 0;
        for (int y = 0; y < r.Height(); ++y) {
            for (int x = 0; x < r.Width(); ++x) n += r.At(x, y).a > 0;
        }
        return n;
    };
    MaskedPaint::Paint how;
    // 丸 = Dab と同じ。
    Raster a(40, 40), b(40, 40);
    MaskedPaint pa, pb;
    pa.Begin(&a, how);
    pa.Dab(20, 20, 8, 0.7f, 1);
    (void)pa.End();
    pb.Begin(&b, how);
    DabForm round;
    round.x = round.y = 20;
    round.radius = 8;
    round.hardness = 0.7f;
    pb.ShapedDab(round);
    (void)pb.End();
    CHECK(a.Bytes() == b.Bytes());
    // 平たい (横向き・厚さ 25%): 横に長く、縦に短い。
    Raster flat(40, 40);
    MaskedPaint pf;
    pf.Begin(&flat, how);
    DabForm f = round;
    f.hardness = 1;
    f.roundness = 0.25f;
    pf.ShapedDab(f);
    (void)pf.End();
    CHECK(flat.At(25, 20).a > 200 && flat.At(20, 25).a == 0);
    CHECK(count(flat) < count(a) / 2);
    // 90 度回すと縦に長い。
    Raster tall(40, 40);
    MaskedPaint pt;
    pt.Begin(&tall, how);
    f.angle = 1.5707963f;
    pt.ShapedDab(f);
    (void)pt.End();
    CHECK(tall.At(20, 25).a > 200 && tall.At(25, 20).a == 0);
    // かすれ: 抜ける筋がある・同じ seed は同じ形・かすれ 0 は抜けない。
    auto dry = [&](float amount, uint32_t seed) {
        Raster r(40, 40);
        MaskedPaint p;
        p.Begin(&r, how);
        DabForm d = round;
        d.hardness = 1;
        d.radius = 15;
        d.dry = amount;
        d.seed = seed;
        p.ShapedDab(d);
        (void)p.End();
        return r;
    };
    const Raster full = dry(0, 1), half = dry(0.5f, 7), again = dry(0.5f, 7);
    CHECK(count(half) < count(full) * 0.85f && count(half) > count(full) * 0.15f);
    CHECK(half.Bytes() == again.Bytes());
    // かすれの効きはペンの速さで: 遅いと 0、速いと全部。
    CHECK(DryAmount(0.6f, 0) == 0.f && std::fabs(DryAmount(0.6f, 100) - 0.6f) < 1e-6f);
    CHECK(DryAmount(1, (kDrySlow + kDryFast) * 0.5f) > 0.4f && DryAmount(1, (kDrySlow + kDryFast) * 0.5f) < 0.6f);
    // 1 押しには線の向きが入る。
    StrokeSpacer sp;
    StrokeShape shape;
    sp.Begin(shape);
    std::vector<Dab> dabs;
    sp.Add({0, 0, 1}, dabs);
    sp.Add({0, 30, 1, 1, 9}, dabs);
    CHECK(dabs.size() > 2 && std::fabs(dabs.back().dirY - 1.f) < 1e-4f && dabs.back().speed > 0.f);
}

RM_TEST(PaintShapesAndSnap) {
    StrokeShape s;
    s.size = 2;
    const auto d = PolylineDabs(s, RectOutline(0, 0, 10, 10), true);
    CHECK(d.size() > 40);
    CHECK(std::abs(d.back().x) < 1e-3f && std::abs(d.back().y) < 1e-3f);
    CHECK(EllipseOutline(0, 0, 100, 50).size() == 200);
    float x = 10, y = 1;
    SnapTo45(0, 0, x, y);
    CHECK(std::abs(y) < 1e-4f && std::abs(x - std::sqrt(101.f)) < 1e-3f);
    x = 5, y = -2;
    MakeSquare(0, 0, x, y);
    CHECK(x == 5 && y == -5);
}

namespace {
std::vector<StrokePoint> Smooth(const std::vector<StrokePoint>& in) {
    CurveSmoother sm;
    sm.Begin();
    std::vector<StrokePoint> out;
    for (const StrokePoint& p : in) sm.Add(p, out);
    sm.Finish(out);
    return out;
}
float Dist(const StrokePoint& a, const StrokePoint& b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)); }
}  // namespace

// 曲線は入ってきた点を全部通り、最初と最後の点で始まって終わる。間は細かい (途切れない)。
RM_TEST(CurveSmootherPassesThroughPointsAndFillsGaps) {
    const std::vector<StrokePoint> in{{10, 10, 0.2f}, {60, 15, 0.4f}, {90, 70, 0.6f}, {40, 100, 0.8f}, {0, 60, 1.f}};
    const std::vector<StrokePoint> out = Smooth(in);
    CHECK(!out.empty());
    CHECK(Dist(out.front(), in.front()) < 1e-4f);
    CHECK(Dist(out.back(), in.back()) < 1e-4f);
    for (const StrokePoint& p : in) {
        bool found = false;
        for (const StrokePoint& q : out) found = found || Dist(p, q) < 1e-3f;
        CHECK(found);
    }
    float maxGap = 0;
    for (size_t i = 1; i < out.size(); ++i) maxGap = std::max(maxGap, Dist(out[i - 1], out[i]));
    CHECK(maxGap <= CurveSmoother::kStep * 1.6f);
    // 筆圧は点の間で 0.2 から 1 へ: 範囲の外へ出ない
    for (const StrokePoint& q : out) CHECK(q.pressure >= 0.2f - 1e-5f && q.pressure <= 1.f + 1e-5f);
}

// 角ばらない: まばらな点 (円の上の 8 点。直線でつなぐと 1 つの角で 45 度曲がる) が、細かく少しずつ曲がる線になる。
RM_TEST(CurveSmootherRoundsCorners) {
    std::vector<StrokePoint> in;
    for (int i = 0; i <= 8; ++i) {
        const float a = 6.2831853f * i / 8.f;
        in.push_back({100 + 60 * std::cos(a), 100 + 60 * std::sin(a), 1.f});
    }
    const std::vector<StrokePoint> out = Smooth(in);
    float maxTurn = 0;
    for (size_t i = 2; i < out.size(); ++i) {
        const float ax = out[i - 1].x - out[i - 2].x, ay = out[i - 1].y - out[i - 2].y;
        const float bx = out[i].x - out[i - 1].x, by = out[i].y - out[i - 1].y;
        const float la = std::sqrt(ax * ax + ay * ay), lb = std::sqrt(bx * bx + by * by);
        if (la < 1e-3f || lb < 1e-3f) continue;
        const float cosT = std::clamp((ax * bx + ay * by) / (la * lb), -1.f, 1.f);
        maxTurn = std::max(maxTurn, std::acos(cosT));
    }
    CHECK(maxTurn < 0.1f);  // (約 6 度。直線でつなぐと 0.785)
    // 円から大きく外れない (点の間がふくらみすぎない)
    for (const StrokePoint& q : out) CHECK(std::fabs(Dist(q, {100, 100, 1}) - 60.f) < 3.f);
}

// 1 点だけ (押しただけ) は 1 点。同じ所の点は増やさず、筆圧だけ新しくする。2 点はまっすぐ。
RM_TEST(CurveSmootherShortStrokes) {
    CHECK(Smooth({{5, 5, 0.5f}}).size() == 1);
    const std::vector<StrokePoint> still = Smooth({{5, 5, 0.5f}, {5.05f, 5, 0.6f}, {5, 5.05f, 0.7f}});
    CHECK(still.size() == 1);
    const std::vector<StrokePoint> two = Smooth({{0, 0, 1}, {10, 0, 1}});
    CHECK(two.size() >= 10);
    for (const StrokePoint& q : two) CHECK(std::fabs(q.y) < 1e-4f && q.x >= -1e-4f && q.x <= 10 + 1e-4f);
    // 行ったり来たり (同じ線を戻る) しても、ふくらんで輪にならない
    const std::vector<StrokePoint> back = Smooth({{0, 0, 1}, {20, 0, 1}, {0, 0.5f, 1}, {20, 1, 1}});
    for (const StrokePoint& q : back) CHECK(q.x > -6.f && q.x < 26.f && std::fabs(q.y) < 6.f);
}

// 筆圧のカーブ: まっすぐはそのまま。点を通り、両端は 0 と 1 の所。上がり続ける点なら曲線も下がらない。
RM_TEST(PaintPressureCurveLinearAndThroughPoints) {
    const std::vector<CurvePoint> line = LinearCurve();
    for (float x : {0.f, 0.1f, 0.5f, 0.77f, 1.f}) CHECK(std::abs(EvalCurve(line, x) - x) < 1e-5f);
    CHECK(EvalCurve(line, -1.f) == 0.f);  // (外は端)
    CHECK(EvalCurve(line, 2.f) == 1.f);
    // 柔らかい (弱い力で強く): 点を通る。
    const std::vector<CurvePoint> soft = NormalizeCurve({{0, 0}, {0.3f, 0.6f}, {1, 1}});
    CHECK(soft.size() == 3u);
    CHECK(std::abs(EvalCurve(soft, 0.3f) - 0.6f) < 1e-5f);
    CHECK(EvalCurve(soft, 0.15f) > 0.15f);
    // 上がり続ける点 → 曲線も下がらない (行き過ぎない)。
    const std::vector<CurvePoint> steep = NormalizeCurve({{0, 0}, {0.1f, 0.9f}, {0.2f, 0.95f}, {1, 1}});
    float last = -1;
    for (int i = 0; i <= 200; ++i) {
        const float y = EvalCurve(steep, i / 200.f);
        CHECK(y >= last - 1e-6f);
        CHECK(y >= 0.f && y <= 1.f);
        last = y;
    }
    // 両端の上下は効く (一番弱くても 0.2・一番強くても 0.8)。
    const std::vector<CurvePoint> ends = NormalizeCurve({{0, 0.2f}, {1, 0.8f}});
    CHECK(std::abs(EvalCurve(ends, 0.f) - 0.2f) < 1e-5f);
    CHECK(std::abs(EvalCurve(ends, 1.f) - 0.8f) < 1e-5f);
}

// 形を整える: 並べ替え・0..1 に収める・両端を x = 0 / 1 に・近すぎる点を捨てる・数の上限・少なすぎるとまっすぐ。
RM_TEST(PaintPressureCurveNormalize) {
    const std::vector<CurvePoint> n = NormalizeCurve({{0.9f, 0.5f}, {0.5f, 2.f}, {0.1f, -1.f}});
    CHECK(n.size() == 3u);
    CHECK((n[0] == CurvePoint{0.f, 0.f}));   // (x 0.1 → 0、y -1 → 0)
    CHECK((n[1] == CurvePoint{0.5f, 1.f}));  // (y 2 → 1)
    CHECK((n[2] == CurvePoint{1.f, 0.5f}));
    CHECK(NormalizeCurve({}) == LinearCurve());
    CHECK(NormalizeCurve({{0.5f, 0.5f}}) == LinearCurve());
    CHECK(NormalizeCurve({{0, 0}, {0.5f, 0.5f}, {0.505f, 0.6f}, {1, 1}}).size() == 3u);  // (近すぎる点)
    std::vector<CurvePoint> many;
    for (int i = 0; i <= 20; ++i) many.push_back({i / 20.f, i / 20.f});
    const std::vector<CurvePoint> capped = NormalizeCurve(many);
    CHECK(capped.size() == kMaxCurvePoints);
    CHECK(capped.back().x == 1.f);
}


// 紙の目 (Grain.h): 0..1・同じ所は同じ値・種類ごとにむらがある・1 押しの濃さを削る式。
RM_TEST(PaintGrain) {
    for (const GrainKind k : {GrainKind::Drawing, GrainKind::Canvas, GrainKind::Watercolor, GrainKind::Rough}) {
        float lo = 1.f, hi = 0.f;
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                const float g = GrainAt(k, x + 0.5f, y + 0.5f);
                CHECK(g >= 0.f && g <= 1.f);
                lo = std::min(lo, g), hi = std::max(hi, g);
            }
        }
        CHECK(hi - lo > 0.4f);  // (でこぼこがある)
        CHECK(GrainAt(k, 12.5f, 30.5f) == GrainAt(k, 12.5f, 30.5f));
        CHECK(GrainAt(k, 12.5f, 30.5f, 2.f) == GrainAt(k, 6.25f, 15.25f));  // (大きさ 2 = 半分の所の値)
    }
    CHECK(GrainAt(GrainKind::None, 3, 4) == 1.f);
    // 強さ 0 は削らない・結果は c 以下・山 (g=1) で濃い (c=1) なら 1・くぼみ (g=0) で薄い所は 0。
    CHECK(GrainCoverage(0.4f, 0.1f, 0.f) == 0.4f);
    CHECK(GrainCoverage(1.f, 1.f, 1.f) == 1.f);
    CHECK(GrainCoverage(0.5f, 0.f, 1.f) == 0.f);
    float last = -1.f;
    for (int i = 0; i <= 10; ++i) {
        const float v = GrainCoverage(0.6f, i / 10.f, 0.8f);
        CHECK(v <= 0.6f + 1e-6f && v >= last - 1e-6f);  // (山ほど濃い)
        last = v;
    }
    // 強く描くほど、くぼみまで入る。
    CHECK(GrainCoverage(1.f, 0.4f, 1.f) > GrainCoverage(0.7f, 0.4f, 1.f));
}

// 紙の目のある 1 押しは、ない 1 押しより薄い所がある。同じ所に押すと同じ (紙はずれない)。
RM_TEST(PaintGrainDab) {
    auto total = [](const Raster& r) {
        long long n = 0;
        for (int y = 0; y < r.Height(); ++y) {
            for (int x = 0; x < r.Width(); ++x) n += r.At(x, y).a;
        }
        return n;
    };
    DabForm f;
    f.x = f.y = 32;
    f.radius = 20;
    f.hardness = 0.8f;
    f.strength = 0.7f;
    Raster plain(64, 64), grainy(64, 64), again(64, 64);
    MaskedPaint p;
    p.Begin(&plain, {});
    p.ShapedDab(f);
    (void)p.End();
    f.grain = GrainKind::Drawing;
    f.grainAmount = 1.f;
    p.Begin(&grainy, {});
    p.ShapedDab(f);
    (void)p.End();
    p.Begin(&again, {});
    p.ShapedDab(f);
    (void)p.End();
    CHECK(total(grainy) < total(plain) * 9 / 10);
    CHECK(total(grainy) > 0);
    CHECK(grainy.Bytes() == again.Bytes());
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) CHECK(grainy.At(x, y).a <= plain.At(x, y).a);
    }
}

// 散らす (スプレー): 粒は筆の丸の中・同じ番号は同じ所・別の 1 押しは別の所・粒は小さい。
RM_TEST(PaintSprayDots) {
    TipStyle s;
    s.sprayCount = 30;
    s.spraySize = 0.1f;
    s.seed = 7;
    Dab d;
    d.x = 100, d.y = 50, d.radius = 20, d.index = 3;
    int moved = 0;
    for (int i = 0; i < s.sprayCount; ++i) {
        const DabForm a = SprayDot(s, d, i), b = SprayDot(s, d, i);
        CHECK(a.x == b.x && a.y == b.y && a.radius == b.radius);
        CHECK(std::hypot(a.x - d.x, a.y - d.y) <= d.radius + 1e-3f);
        CHECK(a.radius >= 0.5f && a.radius <= d.radius * 0.1f * 1.4f + 1e-3f);
        Dab e = d;
        e.index = 4;
        const DabForm c = SprayDot(s, e, i);
        moved += c.x != a.x || c.y != a.y;
    }
    CHECK(moved > 25);
    // 粒々: 描くと筆の丸の一部だけに色が付く。
    Raster r(200, 100);
    MaskedPaint p;
    p.Begin(&r, {});
    FormTip(s).Stamp(p, d);
    (void)p.End();
    int inked = 0;
    for (int y = 30; y < 70; ++y) {
        for (int x = 80; x < 120; ++x) inked += r.At(x, y).a > 0;
    }
    CHECK(inked > 20 && inked < 900);  // (丸の全部は約 1257)
}

// 縁を濃く (水彩): 線の中は薄く、縁は濃いまま。下の色を混ぜる: 描く色が下の色へ寄る。
RM_TEST(PaintWetEdgeAndUnderMix) {
    CHECK(WetEdgeFactor(1.f, 0.f, 1.f) == 1.f);
    CHECK(std::abs(WetEdgeFactor(1.f, 1.f, 1.f) - 0.3f) < 1e-5f);
    CHECK(WetEdgeFactor(1.f, 1.f, 0.f) == 1.f);
    Raster r(80, 40);
    MaskedPaint::Paint how;
    how.wetEdge = 1.f;
    how.wetEdgeWidth = 4;
    MaskedPaint p;
    p.Begin(&r, how);
    for (int x = 10; x <= 70; x += 2) p.Dab(static_cast<float>(x), 20, 12, 1, 1);
    (void)p.End();
    CHECK(r.At(40, 20).a < 120);           // (真ん中は薄い)
    CHECK(r.At(40, 9).a > r.At(40, 20).a);  // (縁は濃い)
    // 下の色を混ぜる: 青の上に赤を半分混ぜて描くと、赤と青の間の色。
    Raster blue(10, 10, {0, 0, 255, 255});
    MaskedPaint::Paint red;
    red.color = {255, 0, 0, 255};
    red.underMix = 0.5f;
    p.Begin(&blue, red);
    p.Dab(5, 5, 4, 1, 1);
    (void)p.End();
    const Rgba8 c = blue.At(5, 5);
    CHECK(c.r > 100 && c.r < 160 && c.b > 100 && c.b < 160 && c.a == 255);
}

// 混ぜる筆 (MixDab): 色の混ぜ方・指先は引きずる・ぼかしは境目をなだらかに・厚塗りは下の色を拾う・Undo で戻る。
RM_TEST(PaintMixDab) {
    // 乗算済みで混ぜる: 透明と赤の真ん中は、半分透けた赤 (黒ずまない)。
    const Rgba8 half = MixColor({0, 0, 0, 0}, {255, 0, 0, 255}, 0.5f);
    CHECK(half.r == 255 && half.g == 0 && half.a >= 127 && half.a <= 128);
    CHECK(MixColor({1, 2, 3, 4}, {9, 9, 9, 9}, 0.f) == (Rgba8{1, 2, 3, 4}));

    // 左が赤・右が透明。左から右へ指先でなぞると、右に赤が引きずられる。
    auto halfRed = [] {
        Raster r(60, 20);
        for (int y = 0; y < 20; ++y) {
            for (int x = 0; x < 30; ++x) r.Set(x, y, {255, 0, 0, 255});
        }
        return r;
    };
    Raster smudge = halfRed();
    const Raster original = smudge;
    MaskedPaint p;
    p.Begin(&smudge, {});
    MixState s;
    s.mode = MixMode::Smudge;
    s.amount = 0.9f;
    DabForm f;
    f.radius = 6, f.hardness = 0.5f, f.y = 10;
    for (float x = 20; x <= 44; x += 1.f) {
        f.x = x;
        p.MixDab(f, s);
    }
    CHECK(smudge.At(36, 10).a > 60 && smudge.At(36, 10).r == 255);
    // Undo で元に戻る。
    TileEdit edit = p.End();
    CHECK(!edit.Empty());
    edit.Apply(smudge, false);
    CHECK(smudge == original);

    // ぼかし: 境目の両側が中間に・遠くは変わらない。
    Raster blur = halfRed();
    p.Begin(&blur, {});
    MixState b;
    b.mode = MixMode::Blur;
    b.amount = 1.f;
    f.x = 30, f.radius = 8, f.hardness = 1;
    p.MixDab(f, b);
    (void)p.End();
    CHECK(blur.At(28, 10).a < 255 && blur.At(31, 10).a > 0);
    CHECK(blur.At(5, 10).a == 255 && blur.At(55, 10).a == 0);

    // 厚塗り: 白の上を黒で塗ると、拾った白が混ざって後ろほど明るくなる (拾わなければ黒のまま)。
    auto oil = [&](float pickup) {
        Raster white(120, 20, {255, 255, 255, 255});
        MaskedPaint q;
        MaskedPaint::Paint how;
        how.color = {0, 0, 0, 255};
        q.Begin(&white, how);
        MixState m;
        m.mode = MixMode::Pickup;
        m.amount = 1.f;
        m.pickup = pickup;
        DabForm g;
        g.radius = 5, g.hardness = 1, g.y = 10;
        for (float x = 10; x <= 110; x += 2.f) {
            g.x = x;
            q.MixDab(g, m);
        }
        (void)q.End();
        return white;
    };
    const Raster none = oil(0.f), picked = oil(0.2f);
    CHECK(none.At(100, 10).r == 0);
    CHECK(picked.At(100, 10).r > picked.At(12, 10).r + 40);
    CHECK(picked.At(100, 10).a == 255);

    // 透明の所を守る: 透明度は変わらない。
    Raster locked = halfRed();
    MaskedPaint::Paint keep;
    keep.lockAlpha = true;
    p.Begin(&locked, keep);
    MixState lk;
    lk.mode = MixMode::Smudge;
    lk.amount = 1.f;
    f.radius = 6;
    for (float x = 40; x >= 20; x -= 1.f) {
        f.x = x;
        p.MixDab(f, lk);
    }
    (void)p.End();
    for (int x = 0; x < 60; ++x) CHECK(locked.At(x, 10).a == original.At(x, 10).a);
}

// 散布の形 (P3b): 真ん中は形の中・角は外・形ごとに違う・縮めても形が残る。
RM_TEST(PaintStampShapes) {
    std::vector<Raster> made;
    for (const StampShape s : {StampShape::Leaf, StampShape::Star, StampShape::Petal, StampShape::Grass, StampShape::Circle, StampShape::Heart}) {
        const Raster r = MakeStampShape(s, 64);
        CHECK(r.Width() == 64 && r.Height() == 64);
        CHECK(r.At(0, 0).a == 0 && r.At(63, 0).a == 0 && r.At(0, 63).a == 0 && r.At(63, 63).a == 0);
        int inside = 0;
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) inside += r.At(x, y).a > 128;
        }
        CHECK(inside > 150 && inside < 64 * 64 * 0.85);
        CHECK(r.At(32, 32).r == 255 || r.At(32, 32).a == 0);  // (白)
        for (const Raster& o : made) CHECK(!(o == r));
        made.push_back(r);
    }
    CHECK(MakeStampShape(StampShape::Circle, 64).At(32, 32).a == 255);
    CHECK(MakeStampShape(StampShape::Star, 64).At(32, 6).a > 0);  // (星の角が上)
    // 縮める: 長い辺が上限に・小さい絵はそのまま・半分透けた所は半分。
    const Raster big = MakeStampShape(StampShape::Circle, 100);
    const Raster shrunk = ShrinkToFit(big, 25);
    CHECK(shrunk.Width() == 25 && shrunk.Height() == 25 && shrunk.At(12, 12).a == 255 && shrunk.At(0, 0).a == 0);
    CHECK(ShrinkToFit(shrunk, 50) == shrunk);
    Raster half(4, 2);
    half.Set(0, 0, {255, 0, 0, 255});
    half.Set(1, 0, {255, 0, 0, 255});
    half.Set(0, 1, {255, 0, 0, 255});
    half.Set(1, 1, {255, 0, 0, 255});
    const Raster h1 = ShrinkToFit(half, 2);
    CHECK(h1.Width() == 2 && h1.Height() == 1 && h1.At(0, 0) == (Rgba8{255, 0, 0, 255}) && h1.At(1, 0).a == 0);
    const Raster h2 = ShrinkToFit(half, 1);
    CHECK(h2.At(0, 0).r == 255 && h2.At(0, 0).a >= 127 && h2.At(0, 0).a <= 128);  // (透明と混ぜても黒ずまない)
}

// 散布のばらつき: 同じ番号は同じ・散らばりの中・大きさは小さくなる向きだけ・線の向き・色のばらつき。
RM_TEST(PaintScatterStamp) {
    ScatterStyle s;
    s.spread = 1.5f;
    s.sizeJitter = 0.5f;
    s.hueJitter = 0.2f;
    s.lightJitter = 0.4f;
    s.seed = 9;
    Dab d;
    d.x = 50, d.y = 50, d.radius = 10, d.index = 2, d.dirX = 0, d.dirY = 1;
    int moved = 0, colors = 0;
    for (int i = 0; i < 20; ++i) {
        const StampForm a = ScatterStamp(s, d, {200, 60, 60, 255}, i), b = ScatterStamp(s, d, {200, 60, 60, 255}, i);
        CHECK(a.x == b.x && a.y == b.y && a.size == b.size && a.angle == b.angle && a.tint == b.tint);
        CHECK(std::hypot(a.x - d.x, a.y - d.y) <= 15.f + 1e-3f);
        CHECK(a.size <= 20.f + 1e-4f && a.size >= 10.f - 1e-4f);
        CHECK(a.tint.a == 255);
        moved += std::hypot(a.x - d.x, a.y - d.y) > 1.f;
        colors += !(a.tint == Rgba8{200, 60, 60, 255});
    }
    CHECK(moved > 15 && colors > 15);
    // ばらつきなし: 線の上・同じ大きさ・同じ色。線の向きに合わせる: 下へ進む線なら形の上は下 (180 度)。
    ScatterStyle plain;
    plain.spread = 0;
    plain.followLine = true;
    const StampForm p = ScatterStamp(plain, d, {10, 20, 30, 200}, 0);
    CHECK(p.x == 50 && p.y == 50 && p.size == 20.f && p.tint.a == 200);
    CHECK(std::abs(p.tint.r - 10) <= 1 && std::abs(p.tint.g - 20) <= 1 && std::abs(p.tint.b - 30) <= 1);
    CHECK(std::abs(std::abs(p.angle) - 3.14159265f) < 1e-4f);
    d.dirX = 1, d.dirY = 0;
    CHECK(std::abs(ScatterStamp(plain, d, {}, 0).angle - 1.5707963f) < 1e-4f);  // (右へ進む線: 90 度)
}

// 形を置く (StampImage): 描く色で塗る / 画像の色のまま・回す・重ねると濃くなる・消す・透明の所を守る・範囲・Undo。
RM_TEST(PaintStampImage) {
    Raster img(20, 10);  // 左半分が赤・右半分が青 (横長)
    for (int y = 0; y < 10; ++y) {
        for (int x = 0; x < 20; ++x) img.Set(x, y, x < 10 ? Rgba8{255, 0, 0, 255} : Rgba8{0, 0, 255, 255});
    }
    StampForm f;
    f.x = 50, f.y = 50, f.size = 40, f.tint = {0, 200, 0, 255};
    Raster a(100, 100);
    MaskedPaint p;
    p.Begin(&a, {});
    p.StampImage(img, f, false);
    TileEdit e = p.End();
    CHECK(a.At(40, 50) == (Rgba8{0, 200, 0, 255}) && a.At(60, 50) == (Rgba8{0, 200, 0, 255}));  // (描く色)
    CHECK(a.At(50, 25).a == 0);  // (横長: 上は空)
    e.Apply(a, false);
    CHECK(a.At(40, 50).a == 0);
    p.Begin(&a, {});
    p.StampImage(img, f, true);
    (void)p.End();
    CHECK(a.At(40, 50) == (Rgba8{255, 0, 0, 255}) && a.At(60, 50) == (Rgba8{0, 0, 255, 255}));  // (画像の色)
    // 90 度回すと縦長: 上が赤 (左だった所)、下が青。
    Raster r(100, 100);
    f.angle = 1.5707963f;
    p.Begin(&r, {});
    p.StampImage(img, f, true);
    (void)p.End();
    CHECK(r.At(50, 40).r == 255 && r.At(50, 60).b == 255 && r.At(30, 50).a == 0);
    // 半分の濃さを 2 回置くと濃くなる。
    Raster h(100, 100);
    f.angle = 0, f.strength = 0.5f;
    p.Begin(&h, {});
    p.StampImage(img, f, false);
    const uint8_t once = h.At(40, 50).a;
    p.StampImage(img, f, false);
    (void)p.End();
    CHECK(once >= 126 && once <= 129 && h.At(40, 50).a > once + 50);
    // 消す: 置いた形の所が透明に。透明の所を守る: 透明度は変わらない。
    Raster full(100, 100, {9, 9, 9, 255});
    MaskedPaint::Paint erase;
    erase.erase = true;
    f.strength = 1;
    p.Begin(&full, erase);
    p.StampImage(img, f, false);
    (void)p.End();
    CHECK(full.At(40, 50).a == 0 && full.At(5, 5).a == 255);
    Raster lock(100, 100);
    lock.Set(40, 50, {0, 0, 0, 100});
    MaskedPaint::Paint keep;
    keep.lockAlpha = true;
    p.Begin(&lock, keep);
    p.StampImage(img, f, false);
    (void)p.End();
    CHECK(lock.At(40, 50).a == 100 && lock.At(40, 50).g == 200 && lock.At(42, 50).a == 0);
    // 範囲選択の外には置かない。
    std::vector<uint8_t> clip(100 * 100, 0);
    for (int y = 0; y < 100; ++y) {
        for (int x = 0; x < 50; ++x) clip[static_cast<size_t>(y) * 100 + x] = 255;
    }
    Raster c(100, 100);
    MaskedPaint::Paint clipped;
    clipped.clip = &clip;
    p.Begin(&c, clipped);
    p.StampImage(img, f, false);
    (void)p.End();
    CHECK(c.At(40, 50).a == 255 && c.At(60, 50).a == 0);
}

// トーンの網点 (core/paint/Halftone。NEXT_DESIGN 17-d): 線数と dpi・描いた濃さ・広い所の平均が濃さ・合成。
RM_TEST(PaintHalftone) {
    CHECK(std::abs(HalftonePeriod(350, 60) - 350.f / 60.f) < 1e-4f);
    CHECK(HalftonePeriod(72, 60) == kMinHalftonePeriod);  // (細かすぎる網点は作らない)
    CHECK(HalftonePeriod(350, 0) == kMinHalftonePeriod);
    CHECK(ToneDarkness({0, 0, 0, 255}) > 0.999f);
    CHECK(ToneDarkness({255, 255, 255, 255}) < 0.001f);
    CHECK(ToneDarkness({0, 0, 0, 0}) == 0.f);
    CHECK(std::abs(ToneDarkness({0, 0, 0, 128}) - 128.f / 255.f) < 1e-4f);
    auto average = [](HalftoneKind k, float d) {
        double sum = 0;
        for (int y = 0; y < 160; ++y) {
            for (int x = 0; x < 160; ++x) sum += HalftoneInk(k, 10.f, 45.f, x + 0.5f, y + 0.5f, d);
        }
        return static_cast<float>(sum / (160.0 * 160.0));
    };
    for (const HalftoneKind k : {HalftoneKind::Dot, HalftoneKind::Square, HalftoneKind::Line, HalftoneKind::Cross, HalftoneKind::Sand}) {
        float last = 0;
        for (const float d : {0.2f, 0.4f, 0.6f, 0.8f}) {
            const float a = average(k, d);
            CHECK(std::abs(a - d) < 0.05f);
            CHECK(a > last);  // (濃いほど濃い)
            last = a;
        }
        CHECK(HalftoneInk(k, 10.f, 45.f, 3.5f, 7.5f, 0.f) == 0.f);
        CHECK(HalftoneInk(k, 10.f, 45.f, 3.5f, 7.5f, 1.f) == 1.f);
        CHECK(HalftoneInk(k, 10.f, 45.f, 13.5f, 2.5f, 0.3f) == HalftoneInk(k, 10.f, 45.f, 13.5f, 2.5f, 0.3f));  // 同じ所はいつも同じ
    }
    // 丸の網点: マスの中心は黒・角は白 (薄いとき)。濃いとき (50% を越える) は角が白い穴。
    CHECK(HalftoneInk(HalftoneKind::Dot, 10.f, 0.f, 5.f, 5.f, 0.3f) == 1.f);
    CHECK(HalftoneInk(HalftoneKind::Dot, 10.f, 0.f, 0.2f, 0.2f, 0.3f) == 0.f);
    CHECK(HalftoneInk(HalftoneKind::Dot, 10.f, 0.f, 0.2f, 0.2f, 0.9f) == 0.f);
    CHECK(HalftoneInk(HalftoneKind::Dot, 10.f, 0.f, 2.5f, 5.f, 0.9f) == 1.f);

    // 1 点: 透明は透明・インクの色・濃さは描いた濃さ x レイヤーの濃さ。
    ToneStyle st;
    st.kind = HalftoneKind::Line;
    st.period = 10.f;
    st.angle = 0.f;
    st.density = 0.5f;
    st.ink = {200, 0, 0, 255};
    CHECK(TonePixel(st, {0, 0, 0, 0}, 0, 5).a == 0);
    CHECK(TonePixel(st, {0, 0, 0, 255}, 0, 5) == (Rgba8{200, 0, 0, 255}));  // (線の真ん中)
    CHECK(TonePixel(st, {0, 0, 0, 255}, 0, 0).a == 0);                       // (線と線の間)
    CHECK(TonePixel(st, {255, 255, 255, 255}, 0, 5).a == 0);                 // 白で描いた所は網点なし

    // 合成: 白の上に、黒で塗ったトーンのレイヤー (濃さ 30%) -> 平均の暗さは 30% くらい。描いていない所はそのまま。
    Raster dst(80, 80, {255, 255, 255, 255});
    Raster src(80, 80);
    for (int y = 0; y < 80; ++y) {
        for (int x = 0; x < 40; ++x) src.Set(x, y, {0, 0, 0, 255});
    }
    ToneStyle dot;
    dot.period = 8.f;
    dot.density = 0.3f;
    ToneOver(dst, src, dot, 1.f, dst.Bounds());
    double dark = 0;
    for (int y = 0; y < 80; ++y) {
        for (int x = 0; x < 40; ++x) dark += 1.0 - dst.At(x, y).r / 255.0;
    }
    CHECK(std::abs(dark / (80.0 * 40.0) - 0.3) < 0.05);
    bool rightWhite = true;
    for (int y = 0; y < 80; ++y) {
        for (int x = 40; x < 80; ++x) rightWhite = rightWhite && dst.At(x, y) == (Rgba8{255, 255, 255, 255});
    }
    CHECK(rightWhite);
    const Raster look = ToneRaster(src, dot);
    CHECK(look.Width() == 80 && look.At(60, 40).a == 0);
    bool solid = false;
    for (int y = 0; y < 80; ++y) {
        for (int x = 0; x < 40; ++x) solid = solid || look.At(x, y) == (Rgba8{0, 0, 0, 255});
    }
    CHECK(solid);  // (網点の真ん中は黒)
}
