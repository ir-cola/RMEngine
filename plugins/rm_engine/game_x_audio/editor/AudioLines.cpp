#include "rm_engine/game_x_audio/editor/AudioLines.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rm::game_x_audio {

namespace {

Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Scale(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Finite(float v) { return std::isfinite(v) ? v : 0.f; }

}  // namespace

void CircleSegments(Vec3 center, Vec3 a, Vec3 b, float radius, int segments, std::vector<LineSeg>& out) {
    if (!(radius > 0) || !std::isfinite(radius)) return;
    const int n = std::max(3, segments);
    auto at = [&](int k) {
        const float t = 2.f * std::numbers::pi_v<float> * static_cast<float>(k) / static_cast<float>(n);
        return Add(center, Add(Scale(a, std::cos(t) * radius), Scale(b, std::sin(t) * radius)));
    };
    Vec3 prev = at(0);
    for (int k = 1; k <= n; ++k) {
        const Vec3 next = at(k == n ? 0 : k);
        out.push_back({prev, next});
        prev = next;
    }
}

void SphereSegments(const LineFrame& f, float radius, bool flat, std::vector<LineSeg>& out) {
    CircleSegments(f.origin, f.right, f.up, radius, kCircleSegments, out);
    if (flat) return;
    CircleSegments(f.origin, f.right, f.forward, radius, kCircleSegments, out);
    CircleSegments(f.origin, f.up, f.forward, radius, kCircleSegments, out);
}

void BoxSegments(const LineFrame& f, Vec3 half, bool flat, std::vector<LineSeg>& out) {
    if (!(half.x > 0) || !(half.y > 0) || (!flat && !(half.z > 0))) return;
    auto corner = [&](float sx, float sy, float sz) {
        return Add(f.origin, Add(Scale(f.right, sx * half.x), Add(Scale(f.up, sy * half.y), Scale(f.forward, sz * half.z))));
    };
    if (flat) {
        const Vec3 p[4] = {corner(-1, -1, 0), corner(1, -1, 0), corner(1, 1, 0), corner(-1, 1, 0)};
        for (int k = 0; k < 4; ++k) out.push_back({p[k], p[(k + 1) % 4]});
        return;
    }
    for (const float sz : {-1.f, 1.f}) {  // 手前と奥の面
        const Vec3 p[4] = {corner(-1, -1, sz), corner(1, -1, sz), corner(1, 1, sz), corner(-1, 1, sz)};
        for (int k = 0; k < 4; ++k) out.push_back({p[k], p[(k + 1) % 4]});
    }
    for (const float sx : {-1.f, 1.f}) {  // それをつなぐ 4 辺
        for (const float sy : {-1.f, 1.f}) out.push_back({corner(sx, sy, -1), corner(sx, sy, 1)});
    }
}

void SourceRangeSegments(Vec3 position, float minDistance, float maxDistance, bool flat, std::vector<LineSeg>& outer,
                         std::vector<LineSeg>& inner) {
    LineFrame f;
    f.origin = position;
    if (flat) f.origin.z = 0;
    SphereSegments(f, Finite(maxDistance), flat, outer);
    // (そのままの距離が聞こえなくなる距離以上: 内側は外と重なるだけなので描かない)
    if (Finite(minDistance) < Finite(maxDistance)) SphereSegments(f, Finite(minDistance), flat, inner);
}

void ZoneSegments(const AudioZone& zone, const LineFrame& frame, Vec3 scale, bool flat, std::vector<LineSeg>& outer,
                  std::vector<LineSeg>& inner) {
    const Vec3 s{std::fabs(Finite(scale.x)), std::fabs(Finite(scale.y)), std::fabs(Finite(scale.z))};
    const float blend = std::max(0.f, Finite(zone.blend));
    if (zone.shape == ZoneShape::Sphere) {
        const float big = flat ? std::max(s.x, s.y) : std::max({s.x, s.y, s.z});
        const float r = std::max(0.f, Finite(zone.radius)) * big;
        SphereSegments(frame, r, flat, outer);
        if (blend > 0 && r - blend > 0) SphereSegments(frame, r - blend, flat, inner);
        return;
    }
    const Vec3 half{std::max(0.f, Finite(zone.size.x)) * s.x * 0.5f, std::max(0.f, Finite(zone.size.y)) * s.y * 0.5f,
                    std::max(0.f, Finite(zone.size.z)) * s.z * 0.5f};
    BoxSegments(frame, half, flat, outer);
    if (blend > 0) BoxSegments(frame, {half.x - blend, half.y - blend, half.z - blend}, flat, inner);
}

}  // namespace rm::game_x_audio
