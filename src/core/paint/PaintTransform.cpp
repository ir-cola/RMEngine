#include "core/paint/PaintTransform.h"

#include <algorithm>
#include <cmath>

namespace rm::paint {

namespace {

constexpr float kPi = 3.14159265358979f;

Pt2 Rotate(Pt2 p, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return {c * p.x - s * p.y, s * p.x + c * p.y};
}

}  // namespace

std::optional<Affine> Affine::Inverse() const {
    const float det = a * d - b * c;
    if (std::fabs(det) < 1e-12f) return std::nullopt;
    Affine i;
    i.a = d / det, i.b = -b / det, i.c = -c / det, i.d = a / det;
    i.tx = -(i.a * tx + i.c * ty);
    i.ty = -(i.b * tx + i.d * ty);
    return i;
}

TransformBox TransformBox::Of(IRect r) {
    TransformBox b;
    b.x0 = static_cast<float>(r.x0), b.y0 = static_cast<float>(r.y0), b.x1 = static_cast<float>(r.x1), b.y1 = static_cast<float>(r.y1);
    b.cx = (b.x0 + b.x1) * 0.5f, b.cy = (b.y0 + b.y1) * 0.5f;
    return b;
}

Affine TransformBox::Matrix() const {
    // p' = 中心 + 回す (倍率 (p - 元の中心))
    const float c = std::cos(angle), s = std::sin(angle);
    Affine m;
    m.a = c * sx, m.b = s * sx, m.c = -s * sy, m.d = c * sy;
    const float ox = (x0 + x1) * 0.5f, oy = (y0 + y1) * 0.5f;
    m.tx = cx - (m.a * ox + m.c * oy);
    m.ty = cy - (m.b * ox + m.d * oy);
    return m;
}

std::array<Pt2, 4> TransformBox::Corners() const {
    const Affine m = Matrix();
    return {m.Apply({x0, y0}), m.Apply({x1, y0}), m.Apply({x1, y1}), m.Apply({x0, y1})};
}

BoxPart HitBox(const TransformBox& b, Pt2 p, float handle) {
    const auto k = b.Corners();
    auto mid = [](Pt2 u, Pt2 v) { return Pt2{(u.x + v.x) * 0.5f, (u.y + v.y) * 0.5f}; };
    const std::pair<Pt2, BoxPart> handles[] = {
        {k[0], BoxPart::TopLeft}, {k[1], BoxPart::TopRight},         {k[2], BoxPart::BottomRight},   {k[3], BoxPart::BottomLeft},
        {mid(k[0], k[1]), BoxPart::Top}, {mid(k[1], k[2]), BoxPart::Right}, {mid(k[2], k[3]), BoxPart::Bottom}, {mid(k[3], k[0]), BoxPart::Left},
    };
    BoxPart best = BoxPart::None;
    float bestD = handle;
    for (const auto& [q, part] : handles) {
        const float d = std::hypot(p.x - q.x, p.y - q.y);
        if (d <= bestD) bestD = d, best = part;
    }
    if (best != BoxPart::None) return best;
    // 中か: 元の四角へ戻して確かめる。
    if (const auto inv = b.Matrix().Inverse()) {
        const Pt2 o = inv->Apply(p);
        if (o.x >= b.x0 && o.x <= b.x1 && o.y >= b.y0 && o.y <= b.y1) return BoxPart::Inside;
    }
    return BoxPart::Rotate;
}

TransformBox DragBox(const TransformBox& start, BoxPart part, Pt2 from, Pt2 to, bool shift) {
    TransformBox b = start;
    switch (part) {
        case BoxPart::None: return b;
        case BoxPart::Inside:
            b.cx += to.x - from.x, b.cy += to.y - from.y;
            return b;
        case BoxPart::Rotate: {
            const float a0 = std::atan2(from.y - start.cy, from.x - start.cx), a1 = std::atan2(to.y - start.cy, to.x - start.cx);
            float a = start.angle + (a1 - a0);
            if (shift) {
                const float step = kPi / 12.f;  // 15 度
                a = std::round(a / step) * step;
            }
            b.angle = a;
            return b;
        }
        default: break;
    }
    // 辺と角: 枠の向き (回す前) で考える。sxSide / sySide: 動かす辺 (-1: 左 / 上、+1: 右 / 下、0: その向きは動かさない)。
    int sxSide = 0, sySide = 0;
    switch (part) {
        case BoxPart::Left: sxSide = -1; break;
        case BoxPart::Right: sxSide = 1; break;
        case BoxPart::Top: sySide = -1; break;
        case BoxPart::Bottom: sySide = 1; break;
        case BoxPart::TopLeft: sxSide = -1, sySide = -1; break;
        case BoxPart::TopRight: sxSide = 1, sySide = -1; break;
        case BoxPart::BottomRight: sxSide = 1, sySide = 1; break;
        case BoxPart::BottomLeft: sxSide = -1, sySide = 1; break;
        default: break;
    }
    const float w = start.Width(), h = start.Height();
    if (w <= 0 || h <= 0) return b;
    // 中心からの、回す前の向きでの位置。押した所とつまみのずれは保つ (押した瞬間に跳ねない)。
    const Pt2 qf = Rotate({from.x - start.cx, from.y - start.cy}, -start.angle);
    const Pt2 qt = Rotate({to.x - start.cx, to.y - start.cy}, -start.angle);
    float sx = start.sx, sy = start.sy;
    float centerX = 0, centerY = 0;  // 新しい中心 (回す前の向き。元の中心から)
    if (sxSide != 0) {
        const float handle = sxSide * w * start.sx * 0.5f, anchor = -handle;
        const float q = handle + (qt.x - qf.x);
        sx = (q - anchor) / (sxSide * w);
    }
    if (sySide != 0) {
        const float handle = sySide * h * start.sy * 0.5f, anchor = -handle;
        const float q = handle + (qt.y - qf.y);
        sy = (q - anchor) / (sySide * h);
    }
    if (shift) {  // 比を保つ: 大きく変わった方に合わせる
        const float kx = sxSide != 0 ? sx / start.sx : 0.f, ky = sySide != 0 ? sy / start.sy : 0.f;
        const float k = sxSide == 0 ? ky : sySide == 0 ? kx : (std::fabs(kx - 1.f) >= std::fabs(ky - 1.f) ? kx : ky);
        sx = start.sx * k, sy = start.sy * k;
    }
    if (sxSide != 0) centerX = -sxSide * w * start.sx * 0.5f + sxSide * w * sx * 0.5f;  // 向かいの辺 + 新しい幅の半分
    if (sySide != 0) centerY = -sySide * h * start.sy * 0.5f + sySide * h * sy * 0.5f;
    const Pt2 c = Rotate({centerX, centerY}, start.angle);
    b.sx = sx, b.sy = sy;
    b.cx = start.cx + c.x, b.cy = start.cy + c.y;
    return b;
}

Rgba8 SampleBilinear(const Raster& r, float x, float y) {
    x -= 0.5f, y -= 0.5f;
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(ix), fy = y - static_cast<float>(iy);
    float acc[4] = {0, 0, 0, 0};
    const float wts[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
    const int xs[4] = {ix, ix + 1, ix, ix + 1}, ys[4] = {iy, iy, iy + 1, iy + 1};
    for (int i = 0; i < 4; ++i) {
        if (wts[i] <= 0) continue;
        const Rgba8 p = r.At(xs[i], ys[i]);  // (外は透明)
        const float a = p.a / 255.f * wts[i];
        acc[0] += p.r * a, acc[1] += p.g * a, acc[2] += p.b * a, acc[3] += a;
    }
    if (acc[3] <= 1e-6f) return {};
    auto byte = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.f, 255.f) + 0.5f); };
    return {byte(acc[0] / acc[3]), byte(acc[1] / acc[3]), byte(acc[2] / acc[3]), byte(acc[3] * 255.f)};
}

IRect DrawTransformed(const Raster& floating, const TransformBox& b, Raster& out) {
    const auto inv = b.Matrix().Inverse();
    if (!inv) return {};
    const auto k = b.Corners();
    float l = k[0].x, rr = k[0].x, t = k[0].y, bb = k[0].y;
    for (const Pt2& p : k) l = std::min(l, p.x), rr = std::max(rr, p.x), t = std::min(t, p.y), bb = std::max(bb, p.y);
    const IRect dst = IRect{static_cast<int>(std::floor(l)) - 1, static_cast<int>(std::floor(t)) - 1, static_cast<int>(std::ceil(rr)) + 1,
                            static_cast<int>(std::ceil(bb)) + 1}
                          .Intersect(out.Bounds());
    for (int y = dst.y0; y < dst.y1; ++y) {
        for (int x = dst.x0; x < dst.x1; ++x) {
            const Pt2 s = inv->Apply({x + 0.5f, y + 0.5f});
            const Rgba8 src = SampleBilinear(floating, s.x - b.x0, s.y - b.y0);
            if (src.a) out.Set(x, y, Over(out.At(x, y), src));
        }
    }
    return dst;
}

Raster LiftOut(Raster& layer, const SelectionMask* sel, IRect r) {
    r = r.Intersect(layer.Bounds());
    Raster f(std::max(1, r.Width()), std::max(1, r.Height()));
    if (r.Empty()) return f;
    const bool masked = sel && !sel->Empty() && sel->w == layer.Width() && sel->h == layer.Height();
    for (int y = r.y0; y < r.y1; ++y) {
        for (int x = r.x0; x < r.x1; ++x) {
            const int m = masked ? sel->At(x, y) : 255;
            if (!m) continue;
            Rgba8 p = layer.At(x, y);
            Rgba8 lifted = p;
            lifted.a = static_cast<uint8_t>((p.a * m + 127) / 255);
            f.Set(x - r.x0, y - r.y0, lifted);
            p.a = static_cast<uint8_t>((p.a * (255 - m) + 127) / 255);
            layer.Set(x, y, p);
        }
    }
    return f;
}

IRect OpaqueBounds(const Raster& r) {
    int l = r.Width(), t = r.Height(), rr = 0, b = 0;
    for (int y = 0; y < r.Height(); ++y) {
        const uint8_t* row = r.Row(y);
        for (int x = 0; x < r.Width(); ++x) {
            if (!row[x * 4 + 3]) continue;
            l = std::min(l, x), rr = std::max(rr, x + 1), t = std::min(t, y), b = std::max(b, y + 1);
        }
    }
    return l < rr ? IRect{l, t, rr, b} : IRect{};
}

SelectionMask TransformMask(const SelectionMask& sel, const TransformBox& b) {
    if (sel.Empty()) return {};
    // 元の四角の中のマスクを持ち上げて (白い絵の透明度にして) 動かし、四角の外の分はそのまま残す。
    const IRect src{static_cast<int>(std::floor(b.x0)), static_cast<int>(std::floor(b.y0)), static_cast<int>(std::ceil(b.x1)),
                    static_cast<int>(std::ceil(b.y1))};
    if (src.Empty()) return sel;
    Raster f(src.Width(), src.Height());
    for (int y = src.y0; y < src.y1; ++y) {
        for (int x = src.x0; x < src.x1; ++x) f.Set(x - src.x0, y - src.y0, {255, 255, 255, sel.At(x, y)});  // (絵の外: 0)
    }
    SelectionMask out = sel;
    const IRect inside = src.Intersect({0, 0, sel.w, sel.h});
    for (int y = inside.y0; y < inside.y1; ++y) std::fill_n(out.v.begin() + static_cast<ptrdiff_t>(y) * sel.w + inside.x0, inside.Width(), uint8_t{0});
    Raster dst(sel.w, sel.h);
    TransformBox bb = b;
    bb.x0 = static_cast<float>(src.x0), bb.y0 = static_cast<float>(src.y0);  // (f の左上)
    bb.x1 = bb.x0 + static_cast<float>(src.Width()), bb.y1 = bb.y0 + static_cast<float>(src.Height());
    if (bb.x0 != b.x0 || bb.y0 != b.y0 || bb.x1 != b.x1 || bb.y1 != b.y1) bb = b;  // (端数のある枠は使わない: 呼ぶ側は整数の四角)
    DrawTransformed(f, bb, dst);
    for (size_t i = 0; i < out.v.size(); ++i) out.v[i] = std::max(out.v[i], dst.Bytes()[i * 4 + 3]);
    if (std::all_of(out.v.begin(), out.v.end(), [](uint8_t a) { return a == 0; })) return {};
    return out;
}

}  // namespace rm::paint
