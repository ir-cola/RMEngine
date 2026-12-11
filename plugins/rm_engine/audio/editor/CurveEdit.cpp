#include "rm_engine/audio/editor/CurveEdit.h"

#include <algorithm>
#include <cmath>

namespace rm::audio {

namespace {

float Unit(float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 0.f; }

bool Before(const CurvePoint& a, const CurvePoint& b) { return a.distance < b.distance; }

}  // namespace

CurvePoint ClampCurvePoint(CurvePoint p) {
    p.distance = Unit(p.distance);
    p.volume = Unit(p.volume);
    return p;
}

std::vector<CurvePoint> EditableCurve(std::span<const CurvePoint> curve, float minDistance, float maxDistance) {
    std::vector<CurvePoint> out = curve.empty() ? DefaultCurve(minDistance, maxDistance) : std::vector<CurvePoint>(curve.begin(), curve.end());
    for (CurvePoint& p : out) p = ClampCurvePoint(p);
    std::stable_sort(out.begin(), out.end(), Before);
    return out;
}

size_t InsertCurvePoint(std::vector<CurvePoint>& curve, CurvePoint p) {
    p = ClampCurvePoint(p);
    const auto at = std::upper_bound(curve.begin(), curve.end(), p, Before);
    const size_t i = static_cast<size_t>(at - curve.begin());
    curve.insert(at, p);
    return i;
}

bool MoveCurvePoint(std::vector<CurvePoint>& curve, size_t i, CurvePoint p) {
    if (i >= curve.size()) return false;
    p = ClampCurvePoint(p);
    const float lo = i > 0 ? curve[i - 1].distance : 0.f;
    const float hi = i + 1 < curve.size() ? curve[i + 1].distance : 1.f;
    p.distance = std::clamp(p.distance, std::min(lo, hi), std::max(lo, hi));
    curve[i] = p;
    return true;
}

bool RemoveCurvePoint(std::vector<CurvePoint>& curve, size_t i) {
    if (i >= curve.size() || curve.size() <= 1) return false;
    curve.erase(curve.begin() + static_cast<std::ptrdiff_t>(i));
    return true;
}

std::vector<Vec2> RolloffLine(Rolloff rolloff, float minDistance, float maxDistance, std::span<const CurvePoint> curve, int samples) {
    std::vector<Vec2> out;
    if (!(maxDistance > 0) || !std::isfinite(maxDistance)) return out;
    const int n = std::max(2, samples);
    std::vector<float> at;
    at.reserve(static_cast<size_t>(n) + curve.size());
    for (int k = 0; k < n; ++k) at.push_back(static_cast<float>(k) / static_cast<float>(n - 1));
    // 自分で描く曲線: 点の所も取る (折れ線の角が丸まらないように)。
    if (rolloff == Rolloff::Custom) {
        for (const CurvePoint& p : curve) at.push_back(Unit(p.distance));
    }
    std::sort(at.begin(), at.end());
    at.erase(std::unique(at.begin(), at.end()), at.end());
    out.reserve(at.size());
    for (const float t : at) out.push_back({t, Unit(RolloffGain(rolloff, t * maxDistance, minDistance, maxDistance, curve))});
    return out;
}

}  // namespace rm::audio
