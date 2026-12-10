#include "rm_engine/particles/runtime/Lines.h"

#include <algorithm>
#include <cmath>

namespace rm::particles {

namespace {

Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Mul(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Length(Vec3 a) { return std::sqrt(Dot(a, a)); }
Vec3 Unit(Vec3 a, Vec3 otherwise) {
    const float l = Length(a);
    return l > 1e-8f ? Mul(a, 1 / l) : otherwise;
}
Vec3 V(const float (&f)[3]) { return {f[0], f[1], f[2]}; }

// 長さ 1 の `d` に直角な 2 本 (長さ 1)。
void Perpendiculars(Vec3 d, Vec3& u, Vec3& v) {
    const Vec3 other = std::abs(d.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    u = Unit(Cross(d, other), {1, 0, 0});
    v = Cross(d, u);
}

// 線と形の交わり (t: 当たるまでの長さ。当たらない・始まりが中: false)。
bool HitSphere(Vec3 center, float radius, Vec3 from, Vec3 dir, float& t, Vec3& n) {
    const Vec3 oc = Sub(from, center);
    const float c = Dot(oc, oc) - radius * radius;
    if (c <= 0) return false;  // (中から)
    const float b = Dot(oc, dir);
    const float h = b * b - c;
    if (b > 0 || h < 0) return false;
    t = -b - std::sqrt(h);
    n = Unit(Sub(Add(from, Mul(dir, t)), center), {0, 1, 0});
    return true;
}

bool HitBox(const CollisionShape& s, Vec3 from, Vec3 dir, float& t, Vec3& n) {
    const Vec3 axes[3] = {V(s.axisX), V(s.axisY), V(s.axisZ)};
    const float half[3] = {s.sizeX, s.sizeY, s.sizeZ};
    const Vec3 d = Sub(from, V(s.center));
    float enter = -1e30f, leave = 1e30f;
    int enterAxis = 0;
    float enterSign = 1;
    bool inside = true;
    for (int k = 0; k < 3; ++k) {
        const float o = Dot(d, axes[k]);
        const float r = Dot(dir, axes[k]);
        if (std::abs(o) > half[k]) inside = false;
        if (std::abs(r) < 1e-9f) {
            if (std::abs(o) > half[k]) return false;
            continue;
        }
        float t0 = (-half[k] - o) / r, t1 = (half[k] - o) / r;
        float sign = -1;  // (t0 は -側の面)
        if (t0 > t1) {
            std::swap(t0, t1);
            sign = 1;
        }
        if (t0 > enter) {
            enter = t0;
            enterAxis = k;
            enterSign = sign;
        }
        leave = std::min(leave, t1);
        if (enter > leave) return false;
    }
    if (inside || enter < 0) return false;
    t = enter;
    n = Mul(axes[enterAxis], enterSign);
    return true;
}

bool HitCapsule(const CollisionShape& s, Vec3 from, Vec3 dir, float& t, Vec3& n) {
    const Vec3 axis = Unit(V(s.axisY), {0, 1, 0});
    const Vec3 pa = Sub(V(s.center), Mul(axis, s.sizeY)), pb = Add(V(s.center), Mul(axis, s.sizeY));
    const float r = s.sizeX;
    // 始まりが中: 線分までの距離が半径以下。
    const Vec3 oa = Sub(from, pa), ba = Sub(pb, pa);
    const float baba = Dot(ba, ba);
    const float along = baba > 1e-12f ? std::clamp(Dot(oa, ba) / baba, 0.f, 1.f) : 0.f;
    if (Length(Sub(from, Add(pa, Mul(ba, along)))) <= r) return false;
    float best = 1e30f;
    // 胴 (無限の円柱の、線分の間の所)。
    const float bard = Dot(ba, dir), baoa = Dot(ba, oa), rdoa = Dot(dir, oa), oaoa = Dot(oa, oa);
    const float a = baba - bard * bard;
    if (a > 1e-9f) {
        const float b = baba * rdoa - baoa * bard;
        const float c = baba * oaoa - baoa * baoa - r * r * baba;
        const float h = b * b - a * c;
        if (h >= 0) {
            const float tt = (-b - std::sqrt(h)) / a;
            const float y = baoa + tt * bard;
            if (tt >= 0 && y > 0 && y < baba) best = tt;
        }
    }
    // 両端の球。
    for (const Vec3 end : {pa, pb}) {
        float tt;
        Vec3 nn;
        if (HitSphere(end, r, from, dir, tt, nn) && tt < best) best = tt;
    }
    if (best >= 1e29f) return false;
    t = best;
    const Vec3 p = Add(from, Mul(dir, t));
    const float k = baba > 1e-12f ? std::clamp(Dot(Sub(p, pa), ba) / baba, 0.f, 1.f) : 0.f;
    n = Unit(Sub(p, Add(pa, Mul(ba, k))), {0, 1, 0});
    return true;
}

bool HitPlane(const CollisionShape& s, Vec3 from, Vec3 dir, float& t, Vec3& n) {
    const Vec3 normal = Unit(V(s.axisY), {0, 1, 0});
    const float dist = Dot(Sub(from, V(s.center)), normal);
    const float toward = Dot(dir, normal);
    if (dist <= 0 || toward >= -1e-9f) return false;  // (下 = 中から、または離れていく)
    t = dist / -toward;
    n = normal;
    return true;
}

struct Rng {
    uint32_t state;
    uint32_t Next() {
        uint32_t x = state += 0x9e3779b9u;
        x ^= x >> 16;
        x *= 0x7feb352du;
        x ^= x >> 15;
        x *= 0x846ca68bu;
        x ^= x >> 16;
        return x;
    }
    float Unit() { return static_cast<float>(Next() & 0xFFFFFF) / 16777216.f; }  // 0 .. 1
    float Signed() { return Unit() * 2 - 1; }                                       // -1 .. 1
};

// a から b へ、`levels` 回半分に分けてずらした折れ線 (両端はそのまま)。
std::vector<Vec3> Zigzag(Vec3 a, Vec3 b, float jagged, int levels, Rng& rng) {
    std::vector<Vec3> points{a, b};
    const Vec3 axis = Unit(Sub(b, a), {0, 0, 1});
    Vec3 u, v;
    Perpendiculars(axis, u, v);
    float amplitude = jagged * Length(Sub(b, a));
    for (int level = 0; level < levels; ++level) {
        std::vector<Vec3> next;
        next.reserve(points.size() * 2);
        for (size_t i = 0; i + 1 < points.size(); ++i) {
            const Vec3 mid = Mul(Add(points[i], points[i + 1]), 0.5f);
            next.push_back(points[i]);
            next.push_back(Add(mid, Add(Mul(u, rng.Signed() * amplitude), Mul(v, rng.Signed() * amplitude))));
        }
        next.push_back(points.back());
        points = std::move(next);
        amplitude *= 0.5f;
    }
    return points;
}

}  // namespace

RayHit CastRay(std::span<const CollisionShape> shapes, Vec3 from, Vec3 dir, float length) {
    RayHit best;
    best.distance = length;
    dir = Unit(dir, {0, 0, 1});
    for (const CollisionShape& s : shapes) {
        float t = 0;
        Vec3 n;
        bool hit = false;
        switch (s.type) {
            case CollisionType::Sphere: hit = HitSphere(V(s.center), s.sizeX, from, dir, t, n); break;
            case CollisionType::Box: hit = HitBox(s, from, dir, t, n); break;
            case CollisionType::Capsule: hit = HitCapsule(s, from, dir, t, n); break;
            case CollisionType::Plane: hit = HitPlane(s, from, dir, t, n); break;
        }
        if (hit && t >= 0 && t <= best.distance) {
            best.hit = true;
            best.distance = t;
            best.normal = n;
        }
    }
    return best;
}

LineEnds AimLine(const ParticleEmitter& e, const float world[16], const Vec3* target, std::span<const CollisionShape> shapes) {
    LineEnds out;
    out.from = {world[12], world[13], world[14]};
    const Vec3 d = e.lineDirection;
    const Vec3 dir = Add(Add(Mul({world[0], world[1], world[2]}, d.x), Mul({world[4], world[5], world[6]}, d.y)), Mul({world[8], world[9], world[10]}, d.z));
    Vec3 unit = Unit(dir, {0, 0, 1});
    float length = std::max(e.lineLength, 0.f);
    if (e.aim == LineAim::Target && target) {
        const Vec3 to = Sub(*target, out.from);
        length = Length(to);
        unit = Unit(to, unit);
    }
    out.to = Add(out.from, Mul(unit, length));
    if (e.lineStops && !shapes.empty() && length > 0) {
        const RayHit h = CastRay(shapes, out.from, unit, length);
        if (h.hit) {
            out.hit = true;
            out.to = Add(out.from, Mul(unit, h.distance));
            out.normal = h.normal;
        }
    }
    return out;
}

void HitFrame(Vec3 point, Vec3 normal, float out[16]) {
    const Vec3 y = Unit(normal, {0, 1, 0});
    Vec3 x, z;
    Perpendiculars(y, z, x);  // (x = y x z の向き: 右手で回しても左手で回しても、粒の形は Y のまわりで丸い)
    const Vec3 cols[4] = {x, y, z, point};
    for (int c = 0; c < 4; ++c) {
        out[c * 4 + 0] = cols[c].x;
        out[c * 4 + 1] = cols[c].y;
        out[c * 4 + 2] = cols[c].z;
        out[c * 4 + 3] = c == 3 ? 1.f : 0.f;
    }
}

std::vector<LinePath> MakeBolt(Vec3 a, Vec3 b, const BoltSettings& s, uint32_t seed) {
    Rng rng{seed * 2654435761u + 1};
    const int detail = std::clamp(s.detail, 1, 8);
    const float jagged = std::clamp(s.jagged, 0.f, 1.f);
    const int branches = std::clamp(s.branches, 0, 32);
    std::vector<LinePath> out;
    out.reserve(static_cast<size_t>(branches) + 1);  // (下の main が out[0] を指したまま足すため、増やしても動かないように)
    LinePath trunk;
    trunk.points = Zigzag(a, b, jagged, detail, rng);
    trunk.width = 1;
    trunk.endWidth = 0.7f;
    out.push_back(std::move(trunk));
    const float length = Length(Sub(b, a));
    if (length < 1e-6f) return out;
    const Vec3 axis = Mul(Sub(b, a), 1 / length);
    Vec3 u, v;
    Perpendiculars(axis, u, v);
    const std::vector<Vec3>& main = out[0].points;
    for (int k = 0; k < branches && main.size() > 2; ++k) {
        // 幹の始まりの方から多く出す (先の方は短い)。
        const float f = rng.Unit() * rng.Unit() * 0.8f + 0.05f;
        const size_t at = std::clamp<size_t>(static_cast<size_t>(f * static_cast<float>(main.size() - 1)), 1, main.size() - 2);
        const Vec3 dir = Unit(Add(axis, Add(Mul(u, rng.Signed() * 1.2f), Mul(v, rng.Signed() * 1.2f))), axis);
        const float len = length * (0.15f + 0.25f * rng.Unit()) * (1 - f * 0.5f);
        LinePath branch;
        branch.points = Zigzag(main[at], Add(main[at], Mul(dir, len)), jagged * 1.3f, std::max(1, detail - 2), rng);
        branch.width = 0.5f;
        branch.endWidth = 0.1f;
        branch.alpha = 0.75f;
        out.push_back(std::move(branch));
    }
    return out;
}

void AppendRibbon(const LinePath& line, float width, Vec3 eye, std::vector<LineVertex>& out) {
    const size_t n = line.points.size();
    if (n < 2 || !(width > 0)) return;
    // 各点の横 (前後の区間の向きの平均とカメラへの向きに直角) と太さ。
    std::vector<Vec3> side(n);
    std::vector<float> along(n);
    float total = 0;
    for (size_t i = 1; i < n; ++i) total += Length(Sub(line.points[i], line.points[i - 1]));
    float run = 0;
    for (size_t i = 0; i < n; ++i) {
        if (i > 0) run += Length(Sub(line.points[i], line.points[i - 1]));
        along[i] = total > 1e-9f ? run / total : static_cast<float>(i) / static_cast<float>(n - 1);
        const Vec3 prev = line.points[i > 0 ? i - 1 : i], next = line.points[i + 1 < n ? i + 1 : i];
        const Vec3 tangent = Unit(Sub(next, prev), {0, 0, 1});
        Vec3 fallbackU, fallbackV;
        Perpendiculars(tangent, fallbackU, fallbackV);
        side[i] = Unit(Cross(tangent, Sub(eye, line.points[i])), fallbackU);
    }
    auto vertex = [&](size_t i, float across) {
        const float w = width * (line.width + (line.endWidth - line.width) * along[i]) * 0.5f;
        const Vec3 p = Add(line.points[i], Mul(side[i], across * w));
        return LineVertex{{p.x, p.y, p.z}, across, along[i], line.alpha};
    };
    out.reserve(out.size() + (n - 1) * 6);
    for (size_t i = 0; i + 1 < n; ++i) {
        const LineVertex a0 = vertex(i, -1), a1 = vertex(i, 1), b0 = vertex(i + 1, -1), b1 = vertex(i + 1, 1);
        out.insert(out.end(), {a0, a1, b1, a0, b1, b0});
    }
}

}  // namespace rm::particles
