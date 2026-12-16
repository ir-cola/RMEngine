#include "core/paint/Stroke.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rm::paint {

float DabRadius(const StrokeShape& s, float pressure) {
    const float p = std::clamp(pressure, 0.f, 1.f);
    const float k = s.pressureSize ? s.minSize + (1.f - s.minSize) * p : 1.f;
    return std::max(0.5f, s.size * 0.5f * k);
}

float DabStrength(const StrokeShape& s, float pressure) { return s.pressureOpacity ? std::clamp(pressure, 0.f, 1.f) : 1.f; }

void StrokeSpacer::Begin(const StrokeShape& shape) {
    shape_ = shape;
    started_ = false;
    traveled_ = 0;
}

void StrokeSpacer::Add(const StrokePoint& p, std::vector<Dab>& out) {
    auto dabAt = [&](float x, float y, float pressure) { out.push_back({x, y, DabRadius(shape_, pressure), DabStrength(shape_, pressure)}); };
    if (!started_) {
        started_ = true;
        last_ = p;
        traveled_ = 0;
        dabAt(p.x, p.y, p.pressure);
        return;
    }
    const float dx = p.x - last_.x, dy = p.y - last_.y;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-4f) {
        last_.pressure = p.pressure;
        return;
    }
    float pos = 0;  // この区間の中で進んだ距離
    for (int guard = 0; guard < 1'000'000; ++guard) {
        const float t = pos / len;
        const float pressure = last_.pressure + (p.pressure - last_.pressure) * t;
        const float step = std::max(0.5f, DabRadius(shape_, pressure) * 2.f * std::max(shape_.spacing, 0.01f));
        if (traveled_ + (len - pos) < step) {
            traveled_ += len - pos;
            break;
        }
        pos += step - traveled_;
        traveled_ = 0;
        const float u = pos / len;
        dabAt(last_.x + dx * u, last_.y + dy * u, last_.pressure + (p.pressure - last_.pressure) * u);
    }
    last_ = p;
}

std::vector<Dab> PolylineDabs(const StrokeShape& shape, const std::vector<StrokePoint>& points, bool closed) {
    StrokeShape s = shape;
    s.pressureSize = s.pressureOpacity = false;
    StrokeSpacer spacer;
    spacer.Begin(s);
    std::vector<Dab> out;
    for (const auto& p : points) spacer.Add({p.x, p.y, 1.f}, out);
    if (closed && points.size() > 2) spacer.Add({points.front().x, points.front().y, 1.f}, out);
    if (!points.empty()) {
        const StrokePoint& end = closed ? points.front() : points.back();
        out.push_back({end.x, end.y, DabRadius(s, 1.f), 1.f});  // 終わりの点も必ず (間隔の端数で届かないことがある)
    }
    return out;
}

std::vector<StrokePoint> RectOutline(float x0, float y0, float x1, float y1) { return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}; }

std::vector<StrokePoint> EllipseOutline(float cx, float cy, float rx, float ry) {
    const float r = std::max(std::abs(rx), std::abs(ry));
    const int n = std::clamp(static_cast<int>(r * 2.f), 16, 2048);
    std::vector<StrokePoint> out;
    out.reserve(n);
    for (int i = 0; i < n; ++i) {
        const float a = 2.f * std::numbers::pi_v<float> * i / n;
        out.push_back({cx + rx * std::cos(a), cy + ry * std::sin(a)});
    }
    return out;
}

void SnapTo45(float x0, float y0, float& x1, float& y1) {
    const float dx = x1 - x0, dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len <= 0) return;
    const float step = std::numbers::pi_v<float> / 4.f;
    const float a = std::round(std::atan2(dy, dx) / step) * step;
    x1 = x0 + std::cos(a) * len;
    y1 = y0 + std::sin(a) * len;
}

void MakeSquare(float x0, float y0, float& x1, float& y1) {
    const float side = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
    x1 = x0 + (x1 >= x0 ? side : -side);
    y1 = y0 + (y1 >= y0 ? side : -side);
}

}  // namespace rm::paint
