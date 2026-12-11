#include "rm_engine/paths/runtime/PathMath.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rm::path {

float Length(Vec3 v) { return std::sqrt(Dot(v, v)); }

std::optional<Vec3> Normalized(Vec3 v) {
    const float len = Length(v);
    if (!(len >= 1e-6f) || !std::isfinite(len)) return std::nullopt;
    return Mul(v, 1.f / len);
}

int PathLine::SegmentCount() const {
    if (circle) return 0;
    const int n = static_cast<int>(points.size());
    if (n < 2) return 0;
    return closed ? n : n - 1;
}

namespace {

// i 番目の点 (輪は回し、線は端で止める)。
Vec3 PointAt(const PathLine& line, int i) {
    const int n = static_cast<int>(line.points.size());
    if (line.closed) {
        i %= n;
        if (i < 0) i += n;
    } else {
        i = std::clamp(i, 0, n - 1);
    }
    return line.points[static_cast<size_t>(i)];
}

// i 番目の点での曲線の向き (Catmull-Rom: 前後の点の差の半分。線の端は隣の点への差)。
Vec3 SlopeAt(const PathLine& line, int i) {
    const int n = static_cast<int>(line.points.size());
    if (!line.closed) {
        if (i <= 0) return Sub(PointAt(line, 1), PointAt(line, 0));
        if (i >= n - 1) return Sub(PointAt(line, n - 1), PointAt(line, n - 2));
    }
    return Mul(Sub(PointAt(line, i + 1), PointAt(line, i - 1)), 0.5f);
}

// 区間 `segment` (点 segment → segment + 1) の t (0..1) の位置と、t での微分。
void Evaluate(const PathLine& line, int segment, float t, Vec3& position, Vec3& derivative) {
    const Vec3 p0 = PointAt(line, segment);
    const Vec3 p1 = PointAt(line, segment + 1);
    if (!line.smooth) {
        position = Add(p0, Mul(Sub(p1, p0), t));
        derivative = Sub(p1, p0);
        return;
    }
    const Vec3 m0 = SlopeAt(line, segment);
    const Vec3 m1 = SlopeAt(line, segment + 1);
    const float t2 = t * t, t3 = t2 * t;
    const float h00 = 2 * t3 - 3 * t2 + 1, h10 = t3 - 2 * t2 + t, h01 = -2 * t3 + 3 * t2, h11 = t3 - t2;
    const float d00 = 6 * t2 - 6 * t, d10 = 3 * t2 - 4 * t + 1, d01 = -6 * t2 + 6 * t, d11 = 3 * t2 - 2 * t;
    position = Add(Add(Mul(p0, h00), Mul(m0, h10)), Add(Mul(p1, h01), Mul(m1, h11)));
    derivative = Add(Add(Mul(p0, d00), Mul(m0, d10)), Add(Mul(p1, d01), Mul(m1, d11)));
}

Vec3 CirclePoint(const PathLine& line, float angle) {
    const float c = std::cos(angle) * line.radius, s = std::sin(angle) * line.radius;
    return line.flat ? Vec3{c, s, 0} : Vec3{c, 0, s};
}

}  // namespace

PathLine BakePath(const Path& path, bool flat, int perSegment) {
    PathLine line;
    line.flat = flat;
    line.smooth = path.smooth;
    perSegment = std::clamp(perSegment, 1, 1000);
    if (path.shape == PathShape::Circle) {
        line.circle = true;
        line.closed = true;
        line.radius = std::isfinite(path.radius) ? std::max(path.radius, 0.001f) : 3.f;
        line.length = 2 * std::numbers::pi_v<float> * line.radius;
        return line;
    }
    line.closed = path.shape == PathShape::Loop;
    line.points.reserve(path.points.size());
    for (const PathPoint& p : path.points) {
        const bool ok = std::isfinite(p.position.x) && std::isfinite(p.position.y) && std::isfinite(p.position.z);
        line.points.push_back(ok ? p.position : Vec3{});
    }
    const int segments = line.SegmentCount();
    line.pointDist.assign(line.points.size(), 0.f);
    if (segments <= 0) return line;
    line.samples.reserve(static_cast<size_t>(segments * perSegment + 1));
    Vec3 before, slope;
    Evaluate(line, 0, 0.f, before, slope);
    line.samples.push_back({0, 0.f, 0.f});
    float dist = 0;
    for (int s = 0; s < segments; ++s) {
        line.pointDist[static_cast<size_t>(s)] = dist;
        for (int k = 1; k <= perSegment; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(perSegment);
            Vec3 at;
            Evaluate(line, s, t, at, slope);
            dist += Length(Sub(at, before));
            before = at;
            line.samples.push_back({s, t, dist});
        }
    }
    if (!line.closed) line.pointDist.back() = dist;
    line.length = dist;
    return line;
}

float WrapDistance(const PathLine& line, float distance) {
    if (!line.Valid() || !std::isfinite(distance)) return 0.f;
    if (line.closed) {
        float d = std::fmod(distance, line.length);
        if (d < 0) d += line.length;
        return d >= line.length ? 0.f : d;
    }
    return std::clamp(distance, 0.f, line.length);
}

PathPose PathPoseAt(const PathLine& line, float distance) {
    PathPose pose;
    if (!line.Valid()) {
        if (!line.points.empty()) pose.position = line.points.front();
        return pose;
    }
    const float d = WrapDistance(line, distance);
    if (line.circle) {
        const float angle = d / line.radius;
        pose.position = CirclePoint(line, angle);
        pose.tangent = line.flat ? Vec3{-std::sin(angle), std::cos(angle), 0} : Vec3{-std::sin(angle), 0, std::cos(angle)};
        return pose;
    }
    // 道のりの表で、d を挟む 2 つ (upper_bound: d より先の最初)。
    const auto it = std::upper_bound(line.samples.begin(), line.samples.end(), d, [](float v, const PathLine::Sample& s) { return v < s.dist; });
    size_t hi = static_cast<size_t>(it - line.samples.begin());
    hi = std::clamp<size_t>(hi, 1, line.samples.size() - 1);
    const PathLine::Sample& a = line.samples[hi - 1];
    const PathLine::Sample& b = line.samples[hi];
    const int segment = b.segment;
    const float t0 = a.segment == b.segment ? a.t : 0.f;  // (区間の境目: 前の区間の t = 1 は、この区間の t = 0)
    const float span = b.dist - a.dist;
    const float f = span > 1e-9f ? std::clamp((d - a.dist) / span, 0.f, 1.f) : 0.f;
    const float t = t0 + (b.t - t0) * f;
    Vec3 derivative;
    Evaluate(line, segment, t, pose.position, derivative);
    pose.tangent = Normalized(derivative);
    if (!pose.tangent) {
        // 微分が 0 になる所 (同じ位置の点が続く): 少し前と少し後の差で。
        Vec3 p0, p1, unused;
        Evaluate(line, segment, std::max(t - 0.01f, 0.f), p0, unused);
        Evaluate(line, segment, std::min(t + 0.01f, 1.f), p1, unused);
        pose.tangent = Normalized(Sub(p1, p0));
    }
    return pose;
}

float PointDistance(const PathLine& line, int point) {
    if (line.circle || point < 0 || static_cast<size_t>(point) >= line.pointDist.size()) return 0.f;
    return line.pointDist[static_cast<size_t>(point)];
}

int SegmentAt(const PathLine& line, float distance) {
    const int segments = line.SegmentCount();
    if (segments <= 0 || !line.Valid()) return -1;
    const float d = WrapDistance(line, distance);
    const auto end = line.pointDist.begin() + segments;
    const auto it = std::upper_bound(line.pointDist.begin(), end, d);
    const int i = static_cast<int>(it - line.pointDist.begin()) - 1;
    return std::clamp(i, 0, segments - 1);
}

std::optional<Vec3> FacingDirection(PathFacing facing, const Vec3& position, const std::optional<Vec3>& tangent, const Vec3& center,
                                    bool flat2d) {
    std::optional<Vec3> want;
    switch (facing) {
        case PathFacing::Keep: return std::nullopt;
        case PathFacing::Forward:
        case PathFacing::ForwardFlat: want = tangent; break;
        case PathFacing::Center:
        case PathFacing::CenterFlat: want = Normalized(Sub(center, position)); break;
    }
    if (!want) return std::nullopt;
    if (!flat2d && (facing == PathFacing::ForwardFlat || facing == PathFacing::CenterFlat)) {
        return Normalized(Vec3{want->x, 0, want->z});
    }
    return want;
}

Vec3 TurnToward(const Vec3& now, const Vec3& want, float turnSpeed, float dt) {
    if (!(turnSpeed > 0) || !(dt > 0)) return want;
    const std::optional<Vec3> from = Normalized(now);
    if (!from) return want;
    const float cosAngle = std::clamp(Dot(*from, want), -1.f, 1.f);
    const float angle = std::acos(cosAngle);
    if (angle < 1e-5f) return want;
    const float k = 1.f - std::exp(-turnSpeed * dt);
    // 回す軸 (真反対のときは、上か横に直角な軸)。
    std::optional<Vec3> axis = Normalized(Cross(*from, want));
    if (!axis) axis = Normalized(Cross(*from, Vec3{0, 1, 0}));
    if (!axis) axis = Normalized(Cross(*from, Vec3{1, 0, 0}));
    if (!axis) return want;
    const float turn = angle * k;
    const Vec3 v = Add(Mul(*from, std::cos(turn)), Mul(Cross(*axis, *from), std::sin(turn)));
    return Normalized(v).value_or(want);
}

}  // namespace rm::path
