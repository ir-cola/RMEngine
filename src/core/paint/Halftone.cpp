#include "core/paint/Halftone.h"

#include "core/paint/PaperGrain.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rm::paint {

namespace {

// 縁からの距離 sd (ピクセル。中が負) -> インクの量 (縁の 1 ピクセルでなめらかに)。
float EdgeInk(float sd) { return std::clamp(0.5f - sd, 0.f, 1.f); }

}  // namespace

float HalftonePeriod(float dpi, float lpi) {
    if (!(lpi > 0.f) || !(dpi > 0.f)) return kMinHalftonePeriod;
    return std::max(kMinHalftonePeriod, dpi / lpi);
}

float ToneDarkness(Rgba8 p) {
    const float lum = (0.299f * p.r + 0.587f * p.g + 0.114f * p.b) / 255.f;
    return std::clamp(p.a / 255.f * (1.f - lum), 0.f, 1.f);
}

float HalftoneInk(HalftoneKind kind, float period, float angle, float x, float y, float density) {
    if (!(density > 0.f)) return 0.f;
    if (density >= 1.f) return 1.f;
    period = std::max(kMinHalftonePeriod, period);
    if (kind == HalftoneKind::Sand) {
        // 間隔の 1/4 の大きさの粒を、粒ごとの決まった数で出す / 出さない。
        const float cell = std::max(1.f, period / 4.f);
        return CellHash(static_cast<int>(std::floor(x / cell)), static_cast<int>(std::floor(y / cell)) + 104729) < density ? 1.f : 0.f;
    }
    const float rad = angle * std::numbers::pi_v<float> / 180.f;
    const float c = std::cos(rad), s = std::sin(rad);
    const float u = (x * c + y * s) / period, v = (-x * s + y * c) / period;
    const float fu = std::abs(u - std::floor(u) - 0.5f), fv = std::abs(v - std::floor(v) - 0.5f);  // マスの中心から (0..0.5)
    constexpr float kPi = std::numbers::pi_v<float>;
    switch (kind) {
        case HalftoneKind::Dot:
            if (density <= 0.5f) {
                const float r = std::sqrt(density / kPi);  // 面積が density の丸
                return EdgeInk((std::hypot(fu, fv) - r) * period);
            } else {
                const float r = std::sqrt((1.f - density) / kPi);  // マスの角の白い丸 (4 つの 1/4 で面積 1 - density)
                return EdgeInk((r - std::hypot(0.5f - fu, 0.5f - fv)) * period);
            }
        case HalftoneKind::Square: {
            const float half = std::sqrt(density) / 2.f;
            return EdgeInk((std::max(fu, fv) - half) * period);
        }
        case HalftoneKind::Line: return EdgeInk((fv - density / 2.f) * period);
        case HalftoneKind::Cross: {
            const float w = 1.f - std::sqrt(1.f - density);  // 縦横の線の太さ (重なりを引いて面積が density)
            return EdgeInk((std::min(fu, fv) - w / 2.f) * period);
        }
        case HalftoneKind::Sand: break;
    }
    return 0.f;
}

Rgba8 TonePixel(const ToneStyle& style, Rgba8 src, int x, int y) {
    if (src.a == 0) return {};
    const float d = ToneDarkness(src) * std::clamp(style.density, 0.f, 1.f);
    const float ink = HalftoneInk(style.kind, style.period, style.angle, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, d);
    if (ink <= 0.f) return {};
    return {style.ink.r, style.ink.g, style.ink.b, static_cast<uint8_t>(std::lround(ink * static_cast<float>(style.ink.a)))};
}

void ToneOver(Raster& dst, const Raster& src, const ToneStyle& style, float opacity, IRect r) {
    if (dst.Width() != src.Width() || dst.Height() != src.Height()) return;
    r = r.Intersect(dst.Bounds());
    for (int y = r.y0; y < r.y1; ++y) {
        uint8_t* d = dst.Row(y) + static_cast<size_t>(r.x0) * 4;
        const uint8_t* s = src.Row(y) + static_cast<size_t>(r.x0) * 4;
        for (int x = r.x0; x < r.x1; ++x, d += 4, s += 4) {
            if (s[3] == 0) continue;
            const Rgba8 t = TonePixel(style, {s[0], s[1], s[2], s[3]}, x, y);
            if (t.a == 0) continue;
            const Rgba8 o = Over({d[0], d[1], d[2], d[3]}, t, opacity);
            d[0] = o.r, d[1] = o.g, d[2] = o.b, d[3] = o.a;
        }
    }
}

Raster ToneRaster(const Raster& src, const ToneStyle& style) {
    Raster out(src.Width(), src.Height());
    ToneOver(out, src, style, 1.f, out.Bounds());
    return out;
}

}  // namespace rm::paint
