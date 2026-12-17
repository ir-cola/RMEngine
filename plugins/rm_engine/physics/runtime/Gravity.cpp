#include "rm_engine/physics/runtime/Gravity.h"

#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace rm::physics {

namespace {

using game_production::Scene;
using game_production::SceneEntity;

Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Mul(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Len(Vec3 a) { return std::sqrt(Dot(a, a)); }
float MaxOf(Vec3 v) { return std::max({v.x, v.y, v.z}); }

constexpr float kTiny = 1e-6f;
constexpr float kFar = std::numeric_limits<float>::infinity();

// ワールド → 場の物から見た向き (軸は長さ 1 で直角)。
Vec3 ToLocal(const GravitySource& s, Vec3 v) { return {Dot(v, s.x), Dot(v, s.y), Dot(v, s.z)}; }
Vec3 ToWorld(const GravitySource& s, Vec3 v) { return Add(Add(Mul(s.x, v.x), Mul(s.y, v.y)), Mul(s.z, v.z)); }

float SphereRadius(const GravitySource& s) { return std::max(s.field.radius, 0.f) * MaxOf(s.scale); }
Vec3 BoxHalf(const GravitySource& s) {
    return {std::max(s.field.size.x, 0.f) * s.scale.x * 0.5f, std::max(s.field.size.y, 0.f) * s.scale.y * 0.5f,
            std::max(s.field.size.z, 0.f) * s.scale.z * 0.5f};
}
float CapsuleRadius(const GravitySource& s) { return std::max(s.field.radius, 0.f) * std::max(s.scale.x, s.scale.z); }
float CapsuleHalf(const GravitySource& s) { return std::max(0.f, std::max(s.field.height, 0.f) * s.scale.y * 0.5f - CapsuleRadius(s)); }

bool InsideLocal(const GravitySource& s, Vec3 l) {
    switch (s.field.reach) {
        case GravityReach::Sphere: {
            const float r = SphereRadius(s);
            return Dot(l, l) <= r * r;
        }
        case GravityReach::Box: {
            const Vec3 h = BoxHalf(s);
            return std::fabs(l.x) <= h.x && std::fabs(l.y) <= h.y && std::fabs(l.z) <= h.z;
        }
        case GravityReach::Capsule: {
            const float r = CapsuleRadius(s), h = CapsuleHalf(s);
            const Vec3 d{l.x, l.y - std::clamp(l.y, -h, h), l.z};
            return Dot(d, d) <= r * r;
        }
        case GravityReach::Everywhere: return true;
    }
    return false;
}

// 形の元 (中心・軸・面) へ向かう向きと、元からの距離。`away`: 元から点へ向かう向き (弱まり方の縁を探す向き)。
struct PullLine {
    Vec3 dir{0, 0, 0};   // 重力の向き (長さ 1。決まらない: 0)
    Vec3 away{0, 0, 0};
    float distance = 0;
};

PullLine ToPoint(const GravitySource& s, Vec3 p) {
    PullLine l;
    const Vec3 v = Sub(s.position, p);
    l.distance = Len(v);
    if (l.distance > kTiny) l.dir = Mul(v, 1 / l.distance), l.away = Mul(l.dir, -1);
    return l;
}

PullLine ToLine(const GravitySource& s, Vec3 p) {
    PullLine l;
    const Vec3 w = Sub(p, s.position);
    const Vec3 radial = Sub(w, Mul(s.y, Dot(w, s.y)));
    l.distance = Len(radial);
    if (l.distance > kTiny) l.away = Mul(radial, 1 / l.distance), l.dir = Mul(l.away, -1);
    return l;
}

PullLine LineOf(const GravitySource& s, Vec3 p) {
    switch (s.field.shape) {
        case GravityShape::Direction: {
            PullLine l;
            const Vec3 d = ToWorld(s, s.field.direction);
            const float len = Len(d);
            if (len > kTiny) l.dir = Mul(d, 1 / len);
            l.distance = Len(Sub(p, s.position));
            return l;
        }
        case GravityShape::Point: return ToPoint(s, p);
        case GravityShape::Line: return ToLine(s, p);
        case GravityShape::Surface: {
            const std::optional<SurfaceHit> hit = s.surface ? s.surface(p) : std::nullopt;
            if (!hit || !(hit->distance >= 0) || !(Len(hit->normal) > kTiny)) return ToPoint(s, p);  // (コライダーが無い・形の中: 中心へ)
            PullLine l;
            l.away = Mul(hit->normal, 1 / Len(hit->normal));
            l.dir = Mul(l.away, -1);
            l.distance = hit->distance;
            return l;
        }
        case GravityShape::Outward: {
            PullLine l = s.field.outwardFrom == GravityOutwardFrom::Point ? ToPoint(s, p) : ToLine(s, p);
            l.dir = Mul(l.dir, -1);  // (元から外へ。縁を探す向きも外へ)
            l.away = l.dir;
            return l;
        }
    }
    return {};
}

}  // namespace

GravityFrom FromShape(GravityShape shape) {
    switch (shape) {
        case GravityShape::Direction: return GravityFrom::Direction;
        case GravityShape::Point: return GravityFrom::Point;
        case GravityShape::Line: return GravityFrom::Line;
        case GravityShape::Surface: return GravityFrom::Surface;
        case GravityShape::Outward: return GravityFrom::Outward;
    }
    return GravityFrom::Scene;
}

bool InsideReach(const GravitySource& s, Vec3 p) { return InsideLocal(s, ToLocal(s, Sub(p, s.position))); }

float ExitDistance(const GravitySource& s, Vec3 p, Vec3 dir) {
    const Vec3 l = ToLocal(s, Sub(p, s.position)), u = ToLocal(s, dir);
    switch (s.field.reach) {
        case GravityReach::Sphere: {
            const float r = SphereRadius(s), b = Dot(l, u), c = Dot(l, l) - r * r;
            return std::max(0.f, -b + std::sqrt(std::max(b * b - c, 0.f)));
        }
        case GravityReach::Box: {
            const Vec3 h = BoxHalf(s);
            float t = kFar;
            auto axis = [&](float pos, float d, float half) {
                if (d > kTiny) t = std::min(t, (half - pos) / d);
                if (d < -kTiny) t = std::min(t, (-half - pos) / d);
            };
            axis(l.x, u.x, h.x), axis(l.y, u.y, h.y), axis(l.z, u.z, h.z);
            return std::max(t, 0.f);
        }
        case GravityReach::Capsule: {
            // (凸の形: 中か外かで半分ずつ狭める)
            float lo = 0, hi = 2 * (CapsuleRadius(s) + CapsuleHalf(s)) + Len(l) + 1;
            if (!InsideLocal(s, l)) return 0;
            for (int i = 0; i < 40; ++i) {
                const float mid = (lo + hi) * 0.5f;
                (InsideLocal(s, Add(l, Mul(u, mid))) ? lo : hi) = mid;
            }
            return lo;
        }
        case GravityReach::Everywhere: return kFar;
    }
    return 0;
}

Vec3 FieldGravity(const GravitySource& s, Vec3 p, float* distance) {
    const PullLine line = LineOf(s, p);
    if (distance) *distance = line.distance;
    float strength = std::max(s.field.strength, 0.f);
    const bool fades = s.field.falloff == GravityFalloff::InverseSquare && s.field.reach != GravityReach::Everywhere &&
                       s.field.shape != GravityShape::Direction && Len(line.away) > kTiny;
    if (fades) {
        // 範囲の縁 (元から点を通って進んだ所: 元からの距離 edge) で strength × edgeRatio。それより近い d0 の内側は strength のまま。
        const float edge = line.distance + ExitDistance(s, p, line.away);
        const float d0 = edge * std::sqrt(std::clamp(s.field.edgeRatio, 0.0001f, 1.f));
        if (line.distance > d0 && line.distance > kTiny) strength *= (d0 / line.distance) * (d0 / line.distance);
    }
    return Mul(line.dir, strength);
}

GravitySample GravityAt(std::span<const GravitySource> sources, Vec3 p, Vec3 sceneGravity) {
    GravitySample out;
    out.gravity = sceneGravity;
    bool any = false;
    const GravitySource* down = nullptr;
    Vec3 downG{0, 0, 0};
    float downDistance = 0;
    Vec3 pulls{0, 0, 0};
    const GravitySource* strongest = nullptr;
    float strongestLen = -1;
    for (const GravitySource& s : sources) {
        if (!s.field.enabled || !InsideReach(s, p)) continue;
        any = true;
        float d = 0;
        const Vec3 g = FieldGravity(s, p, &d);
        if (s.field.work == GravityWork::Pull) {
            pulls = Add(pulls, g);
            if (Len(g) > strongestLen) strongestLen = Len(g), strongest = &s;
            continue;
        }
        // 下にする: 優先度が大きい → 範囲のある (どこまでもでない) → 近い → 先に並んだ物。
        if (down) {
            const bool ranged = s.field.reach != GravityReach::Everywhere, downRanged = down->field.reach != GravityReach::Everywhere;
            if (s.field.priority != down->field.priority) {
                if (s.field.priority < down->field.priority) continue;
            } else if (ranged != downRanged) {
                if (!ranged) continue;
            } else if (!(d < downDistance)) {
                continue;
            }
        }
        down = &s, downG = g, downDistance = d;
    }
    if (!any) return out;
    out.gravity = Add(downG, pulls);
    const GravitySource* from = down ? down : strongest;
    out.from = from ? FromShape(from->field.shape) : GravityFrom::Scene;
    out.entity = from ? from->entity : 0;
    return out;
}

GravitySource SourceOf(int entity, const GravityField& field, const space3d::Mat4& world) {
    const Pose pose = PoseOf(world);
    GravitySource s;
    s.entity = entity;
    s.field = field;
    s.position = pose.position;
    s.x = {pose.turn.m[0][0], pose.turn.m[0][1], pose.turn.m[0][2]};
    s.y = {pose.turn.m[1][0], pose.turn.m[1][1], pose.turn.m[1][2]};
    s.z = {pose.turn.m[2][0], pose.turn.m[2][1], pose.turn.m[2][2]};
    s.scale = {std::fabs(pose.scale.x), std::fabs(pose.scale.y), std::fabs(pose.scale.z)};
    return s;
}

std::vector<GravitySource> GravitySourcesOf(const Scene& scene) {
    std::vector<GravitySource> out;
    const std::string type = reflect::TypeOf<GravityField>().name;
    std::unordered_map<int, EntityPlace> places;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const SceneEntity& e = *t.entity;
        const auto parent = places.find(e.data.parent);
        EntityPlace place;
        const bool placed = PlaceUnder(e, parent != places.end() ? &parent->second : nullptr, place);
        places[e.data.id] = place;
        if (!placed || place.flat || !t.activeInHierarchy) continue;
        const game_production::Component* c = e.FindComponent(type);
        if (!c || !c->Known()) continue;
        const auto& field = *static_cast<const GravityField*>(c->value.Get());
        if (!field.enabled) continue;
        out.push_back(SourceOf(e.data.id, field, place.world3));
    }
    return out;
}

bool HasGravityFields(const Scene& scene) { return !GravitySourcesOf(scene).empty(); }

void GravityLines(const GravitySource& s, std::vector<Segment>& range, std::vector<Segment>& arrows) {
    Pose pose;
    pose.position = s.position;
    const Vec3 axes[3] = {s.x, s.y, s.z};
    for (int c = 0; c < 3; ++c) pose.turn.m[c][0] = axes[c].x, pose.turn.m[c][1] = axes[c].y, pose.turn.m[c][2] = axes[c].z, pose.turn.m[c][3] = 0;
    // 範囲 (どこまでも: 線なし)。大きさは掛けてあるので、形の寸法を世界の大きさで作る。
    ShapeDims dims;
    Vec3 extent{5, 5, 5};  // 矢印を置く広さ (半分)
    switch (s.field.reach) {
        case GravityReach::Sphere:
            dims.kind = ShapeDims::Kind::Sphere;
            dims.radius = SphereRadius(s);
            extent = {dims.radius, dims.radius, dims.radius};
            break;
        case GravityReach::Box:
            dims.kind = ShapeDims::Kind::Box;
            dims.half = BoxHalf(s);
            extent = dims.half;
            break;
        case GravityReach::Capsule:
            dims.kind = ShapeDims::Kind::Capsule;
            dims.radius = CapsuleRadius(s);
            dims.halfHeight = CapsuleHalf(s);
            extent = {dims.radius, dims.radius + dims.halfHeight, dims.radius};
            break;
        case GravityReach::Everywhere: break;
    }
    if (s.field.reach != GravityReach::Everywhere) Outline(dims, pose, false, range);
    // 向きの矢印: 範囲の中の 6 つの点 (軸の上の 0.7 の所) と中心 (形「向き」だけ)。
    const float size = std::max(MaxOf(extent), 0.01f);
    std::vector<Vec3> at;
    for (int k = 0; k < 3; ++k) {
        for (const float sign : {1.f, -1.f}) {
            Vec3 local{0, 0, 0};
            (k == 0 ? local.x : k == 1 ? local.y : local.z) = sign * 0.7f * (k == 0 ? extent.x : k == 1 ? extent.y : extent.z);
            at.push_back(Add(s.position, ToWorld(s, local)));
        }
    }
    if (s.field.shape == GravityShape::Direction) at.push_back(s.position);
    for (const Vec3 q : at) {
        const Vec3 g = FieldGravity(s, q);
        const float len = Len(g);
        if (!(len > kTiny)) continue;
        const Vec3 dir = Mul(g, 1 / len), tip = Add(q, Mul(dir, size * 0.2f));
        arrows.push_back({q, tip});
        // (矢じり: 向きに垂直な 2 本)
        const Vec3 side = std::fabs(dir.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
        Vec3 n{dir.y * side.z - dir.z * side.y, dir.z * side.x - dir.x * side.z, dir.x * side.y - dir.y * side.x};
        n = Mul(n, 1 / std::max(Len(n), kTiny));
        const Vec3 back = Sub(tip, Mul(dir, size * 0.06f));
        arrows.push_back({tip, Add(back, Mul(n, size * 0.04f))});
        arrows.push_back({tip, Sub(back, Mul(n, size * 0.04f))});
    }
}

}  // namespace rm::physics
