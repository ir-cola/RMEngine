#include "rm_engine/physics/editor/OneWayLines.h"

#include "rm_engine/physics/editor/JointEdit.h"
#include "rm_engine/physics/runtime/JointMath.h"
#include "rm_engine/physics/runtime/OneWay.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rm::physics {

namespace {

// 矢印の先: 外に出る長さに対する、戻る長さと横の開き。
constexpr float kHeadLength = 0.35f;
constexpr float kHeadWidth = 0.2f;

struct Bounds {
    Vec3 lo{0, 0, 0}, hi{0, 0, 0};
};

Bounds BoundsOf(std::span<const Vec3> points) {
    Bounds b{points.front(), points.front()};
    for (const Vec3& p : points) {
        b.lo = {std::min(b.lo.x, p.x), std::min(b.lo.y, p.y), std::min(b.lo.z, p.z)};
        b.hi = {std::max(b.hi.x, p.x), std::max(b.hi.y, p.y), std::max(b.hi.z, p.z)};
    }
    return b;
}

float SizeOf(const Bounds& b) { return std::max({b.hi.x - b.lo.x, b.hi.y - b.lo.y, b.hi.z - b.lo.z}); }

// 先の 2 本: `tip` から `up` の逆へ戻り、`side` の両側へ開く。
void Head(Vec3 tip, Vec3 up, Vec3 side, float length, std::vector<Segment>& out) {
    const Vec3 back = JointSub(tip, JointMul(up, length * kHeadLength));
    const Vec3 open = JointMul(side, length * kHeadWidth);
    out.push_back({tip, JointAdd(back, open)});
    out.push_back({tip, JointSub(back, open)});
}

}  // namespace

float OneWayArrowLength(float shapeSize) {
    if (!(shapeSize > 0) || !std::isfinite(shapeSize)) return kOneWayArrowMax;
    return std::clamp(shapeSize * kOneWayArrowShare, kOneWayArrowMin, kOneWayArrowMax);
}

void OneWayArrowFlat(std::span<const Vec3> points, Vec3 upIn, std::vector<Segment>& out) {
    if (points.empty()) return;
    const Vec3 up = OneWayUpOf(upIn);
    const float size = SizeOf(BoundsOf(points));
    // (高さと横は最初の点から測る: 原点から遠い所でも小さい差が消えない)
    const Vec3 origin = points.front();
    float top = -std::numeric_limits<float>::infinity();
    for (const Vec3& p : points) top = std::max(top, JointDot(JointSub(p, origin), up));
    // 平面の中で受け止める側に垂直な向き (2D の平面は z = 0。`up` が平面に無いとき: どれか垂直な向き)。
    const Vec3 side = JointNormalized(JointCross({0, 0, 1}, up)).value_or(PerpendicularTo(up));
    // 一番出ている点たち (辺: 両端、角・円: 1 点) の、横の真ん中。
    const float slack = 1e-4f * std::max(size, 1.f);
    float lo = std::numeric_limits<float>::infinity(), hi = -lo;
    for (const Vec3& p : points) {
        if (JointDot(JointSub(p, origin), up) < top - slack) continue;
        const float s = JointDot(JointSub(p, origin), side);
        lo = std::min(lo, s);
        hi = std::max(hi, s);
    }
    const Vec3 base = JointAdd(origin, JointAdd(JointMul(up, top), JointMul(side, (lo + hi) * 0.5f)));
    const float length = OneWayArrowLength(size);
    const Vec3 tip = JointAdd(base, JointMul(up, length));
    out.push_back({base, tip});
    Head(tip, up, side, length, out);
}

void OneWayArrow3D(std::span<const Vec3> points, Vec3 upIn, std::vector<Segment>& out) {
    if (points.empty()) return;
    const Vec3 up = OneWayUpOf(upIn);
    const Bounds b = BoundsOf(points);
    const Vec3 center = JointMul(JointAdd(b.lo, b.hi), 0.5f);
    float top = 0;
    for (const Vec3& p : points) top = std::max(top, JointDot(JointSub(p, center), up));
    const float length = OneWayArrowLength(SizeOf(b));
    const Vec3 tip = JointAdd(center, JointMul(up, top + length));
    out.push_back({center, tip});
    const Vec3 side = PerpendicularTo(up);
    Head(tip, up, side, length, out);
    Head(tip, up, JointCross(up, side), length, out);
}

std::vector<Vec3> PointsOf(std::span<const Segment> segments) {
    std::vector<Vec3> out;
    out.reserve(segments.size() * 2);
    for (const Segment& s : segments) {
        out.push_back(s.a);
        out.push_back(s.b);
    }
    return out;
}

}  // namespace rm::physics
