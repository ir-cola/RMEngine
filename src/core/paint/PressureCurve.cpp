#include "core/paint/PressureCurve.h"

#include <algorithm>
#include <cmath>

namespace rm::paint {

namespace {
float Clamp01(float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 0.f; }
}  // namespace

std::vector<CurvePoint> LinearCurve() { return {{0.f, 0.f}, {1.f, 1.f}}; }

std::vector<CurvePoint> NormalizeCurve(std::vector<CurvePoint> points) {
    for (CurvePoint& p : points) p = {Clamp01(p.x), Clamp01(p.y)};
    std::stable_sort(points.begin(), points.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
    if (points.size() < 2) return LinearCurve();
    // 両端は x = 0 と x = 1 (端の点の上下はそのまま)。
    points.front().x = 0.f;
    points.back().x = 1.f;
    std::vector<CurvePoint> out;
    out.push_back(points.front());
    for (size_t i = 1; i + 1 < points.size(); ++i) {
        const CurvePoint& p = points[i];
        if (p.x - out.back().x < kMinCurvePointGap || 1.f - p.x < kMinCurvePointGap) continue;
        if (out.size() + 1 >= kMaxCurvePoints) break;
        out.push_back(p);
    }
    out.push_back(points.back());
    return out;
}

float EvalCurve(std::span<const CurvePoint> pts, float x) {
    x = Clamp01(x);
    if (pts.size() < 2) return x;
    if (x <= pts.front().x) return Clamp01(pts.front().y);
    if (x >= pts.back().x) return Clamp01(pts.back().y);
    const size_t n = pts.size();
    size_t k = 0;
    while (k + 2 < n && x > pts[k + 1].x) ++k;
    // 区間ごとの傾きと、点ごとの接線 (Fritsch-Carlson で行き過ぎないように抑える)。
    auto slope = [&](size_t i) {
        const float dx = pts[i + 1].x - pts[i].x;
        return dx > 1e-6f ? (pts[i + 1].y - pts[i].y) / dx : 0.f;
    };
    auto tangent = [&](size_t i) {
        if (i == 0) return slope(0);
        if (i == n - 1) return slope(n - 2);
        const float a = slope(i - 1), b = slope(i);
        return a * b <= 0.f ? 0.f : (a + b) * 0.5f;
    };
    const float d = slope(k);
    float m0 = tangent(k), m1 = tangent(k + 1);
    if (d == 0.f) {
        m0 = m1 = 0.f;
    } else {
        const float a = m0 / d, b = m1 / d;
        if (a < 0.f) m0 = 0.f;
        if (b < 0.f) m1 = 0.f;
        const float s = a * a + b * b;
        if (s > 9.f) {
            const float t = 3.f / std::sqrt(s);
            m0 = t * a * d;
            m1 = t * b * d;
        }
    }
    const float h = pts[k + 1].x - pts[k].x;
    if (h <= 1e-6f) return Clamp01(pts[k + 1].y);
    const float t = (x - pts[k].x) / h, t2 = t * t, t3 = t2 * t;
    const float y = (2 * t3 - 3 * t2 + 1) * pts[k].y + (t3 - 2 * t2 + t) * h * m0 + (-2 * t3 + 3 * t2) * pts[k + 1].y + (t3 - t2) * h * m1;
    return Clamp01(y);
}

}  // namespace rm::paint
