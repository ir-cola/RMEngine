#include "rm_engine/space2d/runtime/Figure.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rm::space2d {

namespace {

constexpr float kPi = std::numbers::pi_v<float>;

// 中心 `c`・半径 (rx, ry) の楕円の、角度 `from` から `to` まで (`steps` 個に分けた両端を含む点)。
void Ellipse(std::vector<Vec2>& out, Vec2 c, float rx, float ry, float from, float to, int steps) {
    for (int i = 0; i <= steps; ++i) {
        const float a = from + (to - from) * static_cast<float>(i) / static_cast<float>(steps);
        out.push_back({c.x + rx * std::cos(a), c.y + ry * std::sin(a)});
    }
}

}  // namespace

std::vector<Vec2> ConvexHull(std::vector<Vec2> pts) {
    std::sort(pts.begin(), pts.end(), [](Vec2 a, Vec2 b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    if (pts.size() < 3) return {};
    auto cross = [](Vec2 o, Vec2 a, Vec2 b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
    std::vector<Vec2> h(pts.size() * 2);
    size_t k = 0;
    for (const Vec2& p : pts) {  // (下の縁)
        while (k >= 2 && cross(h[k - 2], h[k - 1], p) <= 0) --k;
        h[k++] = p;
    }
    for (size_t i = pts.size() - 1, t = k + 1; i-- > 0;) {  // (上の縁)
        while (k >= t && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    h.resize(k - 1);
    if (h.size() < 3) return {};
    if (std::abs(SignedArea(h)) < 1e-6f) return {};
    return h;
}

float SignedArea(std::span<const Vec2> p) {
    double area = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const Vec2 a = p[i], b = p[(i + 1) % p.size()];
        area += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
    }
    return static_cast<float>(area * 0.5);
}

std::vector<Vec2> FigureOutline(FigureKind kind, const FigureParams& f, Vec2 scale, bool* concaveDropped) {
    if (concaveDropped) *concaveDropped = false;
    const float w = f.size.x, h = f.size.y;
    const int segments = std::clamp(f.segments, 8, 64);
    std::vector<Vec2> pts;
    switch (kind) {
        case FigureKind::Rect: pts = {{-w / 2, -h / 2}, {w / 2, -h / 2}, {w / 2, h / 2}, {-w / 2, h / 2}}; break;
        case FigureKind::Circle: Ellipse(pts, {0, 0}, w / 2, h / 2, 0, 2 * kPi * (1 - 1.f / (segments * 2)), segments * 2 - 1); break;
        case FigureKind::RightTriangle: pts = {{-w / 2, -h / 2}, {w / 2, -h / 2}, {-w / 2, h / 2}}; break;
        case FigureKind::SemiCircle: Ellipse(pts, {0, -h / 4}, w / 2, h / 2, 0, kPi, segments); break;
        case FigureKind::Trapezoid: {
            const float top = w * std::clamp(f.topRatio, 0.f, 1.f), shift = w * std::clamp(f.topShift, -0.5f, 0.5f);
            pts = {{-w / 2, -h / 2}, {w / 2, -h / 2}, {shift + top / 2, h / 2}, {shift - top / 2, h / 2}};
            break;
        }
        case FigureKind::Polygon: pts.assign(f.points.begin(), f.points.end()); break;
    }
    for (Vec2& p : pts) p = {p.x * scale.x, p.y * scale.y};
    const size_t given = pts.size();
    std::vector<Vec2> hull = ConvexHull(std::move(pts));
    if (concaveDropped && kind == FigureKind::Polygon) *concaveDropped = given >= 3 && hull.size() < given;
    return hull;
}

}  // namespace rm::space2d
