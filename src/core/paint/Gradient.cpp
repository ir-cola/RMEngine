#include "core/paint/Gradient.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace rm::paint {

namespace {
uint8_t Byte(float v) { return static_cast<uint8_t>(std::clamp(std::lround(v), 0l, 255l)); }
}  // namespace

float GradientT(const Gradient& g, float px, float py) {
    const float dx = g.x1 - g.x0, dy = g.y1 - g.y0;
    const float len2 = dx * dx + dy * dy;
    if (len2 < 1e-6f) return 1.f;
    if (g.shape == GradientShape::Radial) return std::clamp(std::sqrt(((px - g.x0) * (px - g.x0) + (py - g.y0) * (py - g.y0)) / len2), 0.f, 1.f);
    return std::clamp(((px - g.x0) * dx + (py - g.y0) * dy) / len2, 0.f, 1.f);
}

GradientStop GradientColor(std::span<const GradientStop> stops, float t) {
    if (stops.empty()) return {t, 0, 0, 0, 0};
    std::vector<GradientStop> s(stops.begin(), stops.end());
    std::stable_sort(s.begin(), s.end(), [](const GradientStop& a, const GradientStop& b) { return a.pos < b.pos; });
    if (t <= s.front().pos) return {t, s.front().r, s.front().g, s.front().b, s.front().a};
    if (t >= s.back().pos) return {t, s.back().r, s.back().g, s.back().b, s.back().a};
    size_t i = 1;
    while (i < s.size() && s[i].pos < t) ++i;
    const GradientStop& a = s[i - 1];
    const GradientStop& b = s[i];
    const float span = b.pos - a.pos;
    const float u = span > 1e-6f ? (t - a.pos) / span : 1.f;
    const float al = a.a + (b.a - a.a) * u;
    if (al <= 1e-6f) return {t, 0, 0, 0, 0};
    auto pre = [&](float ca, float cb) { return (ca * a.a + (cb * b.a - ca * a.a) * u) / al; };
    return {t, pre(a.r, b.r), pre(a.g, b.g), pre(a.b, b.b), al};
}

void DrawGradient(const Raster& before, Raster& out, const Gradient& g, float opacity, bool lockAlpha, const std::vector<uint8_t>* clip, IRect r) {
    if (before.Width() != out.Width() || before.Height() != out.Height()) return;
    r = r.Intersect(out.Bounds());
    if (r.Empty()) return;
    const int w = out.Width();
    if (clip && clip->size() != static_cast<size_t>(w) * out.Height()) clip = nullptr;
    opacity = std::clamp(opacity, 0.f, 1.f);
    // 位置 → 色の表 (毎ピクセルで並べ直さない)。
    constexpr int kSteps = 1024;
    std::array<GradientStop, kSteps + 1> lut;
    for (int i = 0; i <= kSteps; ++i) lut[static_cast<size_t>(i)] = GradientColor(g.stops, static_cast<float>(i) / kSteps);
    for (int y = r.y0; y < r.y1; ++y) {
        const uint8_t* b = before.Row(y) + static_cast<size_t>(r.x0) * 4;
        uint8_t* d = out.Row(y) + static_cast<size_t>(r.x0) * 4;
        for (int x = r.x0; x < r.x1; ++x, b += 4, d += 4) {
            const float k = clip ? (*clip)[static_cast<size_t>(y) * w + x] / 255.f : 1.f;
            const GradientStop& col = lut[static_cast<size_t>(std::lround(GradientT(g, x + 0.5f, y + 0.5f) * kSteps))];
            const float s = opacity * col.a * k;
            const Rgba8 src{Byte(col.r * 255.f), Byte(col.g * 255.f), Byte(col.b * 255.f), 255};
            Rgba8 o{b[0], b[1], b[2], b[3]};
            if (s > 0) {
                if (lockAlpha) {
                    o = {Byte(o.r + (src.r - o.r) * s), Byte(o.g + (src.g - o.g) * s), Byte(o.b + (src.b - o.b) * s), o.a};
                } else {
                    o = Over(o, src, s);
                }
            }
            d[0] = o.r, d[1] = o.g, d[2] = o.b, d[3] = o.a;
        }
    }
}

}  // namespace rm::paint
