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
            l.dir = DirectionOf(s);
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

Vec3 DirectionOf(const GravitySource& s) {
    const Vec3 d = ToWorld(s, s.field.direction);
    const float len = Len(d);
    return len > kTiny ? Mul(d, 1 / len) : Vec3{0, 0, 0};
}

GravityReachSize ReachSizeOf(const GravitySource& s) {
    GravityReachSize r;
    switch (s.field.reach) {
        case GravityReach::Sphere: r.radius = SphereRadius(s); break;
        case GravityReach::Box: r.half = BoxHalf(s); break;
        case GravityReach::Capsule:
            r.radius = CapsuleRadius(s);
            r.half = {0, CapsuleHalf(s), 0};
            break;
        case GravityReach::Everywhere: break;
    }
    return r;
}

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

float DepthInside(const GravitySource& s, Vec3 p) {
    const Vec3 l = ToLocal(s, Sub(p, s.position));
    switch (s.field.reach) {
        case GravityReach::Sphere: return SphereRadius(s) - Len(l);
        case GravityReach::Box: {
            const Vec3 h = BoxHalf(s);
            return std::min({h.x - std::fabs(l.x), h.y - std::fabs(l.y), h.z - std::fabs(l.z)});
        }
        case GravityReach::Capsule: {
            const float h = CapsuleHalf(s);
            return CapsuleRadius(s) - Len(Vec3{l.x, l.y - std::clamp(l.y, -h, h), l.z});
        }
        case GravityReach::Everywhere: return kFar;
    }
    return 0;
}

float EdgeShare(const GravitySource& s, Vec3 p) {
    const float width = s.field.edgeBlend;
    if (!(width > 0) || s.field.reach == GravityReach::Everywhere) return 1;
    return std::clamp(DepthInside(s, p) / width, 0.f, 1.f);
}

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
    // 範囲の中の場ごとに: 重力 g・形の元からの距離 d・効く割合 share (境目でなめらかに)。
    struct Hit {
        const GravitySource* s;
        Vec3 g;
        float d, share;
    };
    thread_local std::vector<Hit> downs;  // (剛体ごとに毎刻み呼ぶので、置き場を使い回す)
    downs.clear();
    Vec3 pulls{0, 0, 0};
    float keep = 1;  // シーンの重力が残る割合 (範囲の中の場が 1 つでも全部効くと 0: TestEngine と同じ)
    const GravitySource* strongest = nullptr;
    float strongestLen = 0;
    for (const GravitySource& s : sources) {
        if (!s.field.enabled || !InsideReach(s, p)) continue;
        float d = 0;
        const Vec3 g = FieldGravity(s, p, &d);
        const float share = EdgeShare(s, p);
        keep *= 1 - share;
        if (s.field.work == GravityWork::Pull) {
            pulls = Add(pulls, Mul(g, share));
            if (share > 0 && (!strongest || Len(g) * share > strongestLen)) strongestLen = Len(g) * share, strongest = &s;
            continue;
        }
        downs.push_back({&s, g, d, share});
    }
    // 下にする: 優先度が大きい → 範囲のある (どこまでもでない) → 近い → 先に並んだ物 の順。
    auto ranged = [](const Hit& h) { return h.s->field.reach != GravityReach::Everywhere; };
    std::stable_sort(downs.begin(), downs.end(), [&](const Hit& a, const Hit& b) {
        if (a.s->field.priority != b.s->field.priority) return a.s->field.priority > b.s->field.priority;
        if (ranged(a) != ranged(b)) return ranged(a);
        return a.d < b.d;
    });
    // 先頭から: 一番近い場の混ぜ方で、同じ組 (同じ優先度・範囲のある / なし) をまとめる。効かなかった割合 (left) は次へ。
    Vec3 down{0, 0, 0};
    float left = 1;
    const GravitySource* first = nullptr;
    for (size_t a = 0; a < downs.size() && left > 0;) {
        if (!first && downs[a].share > 0) first = downs[a].s;
        const GravityBlend mode = downs[a].s->field.blend;
        if (mode == GravityBlend::Nearest) {
            down = Add(down, Mul(downs[a].g, downs[a].share * left));
            left *= 1 - downs[a].share;
            ++a;
            continue;
        }
        size_t b = a + 1;
        while (b < downs.size() && downs[b].s->field.priority == downs[a].s->field.priority && ranged(downs[b]) == ranged(downs[a])) ++b;
        Vec3 sum{0, 0, 0};
        float weights = 0, none = 1;
        for (size_t k = a; k < b; ++k) {
            const Hit& h = downs[k];
            none *= 1 - h.share;
            const float w = mode == GravityBlend::Add ? h.share : h.share / std::max(h.d * h.d, 1e-4f);
            sum = Add(sum, Mul(h.g, w));
            weights += w;
        }
        const Vec3 tier = mode == GravityBlend::Add ? sum : (weights > 0 ? Mul(sum, (1 - none) / weights) : Vec3{0, 0, 0});
        down = Add(down, Mul(tier, left));
        left *= none;
        a = b;
    }
    GravitySample out;
    out.gravity = Add(Add(down, pulls), Mul(sceneGravity, keep));
    const GravitySource* from = first ? first : strongest;
    out.from = from ? FromShape(from->field.shape) : GravityFrom::Scene;
    out.entity = from ? from->entity : 0;
    return out;
}

namespace {
GravitySource Placed(int entity, const GravityField& field, const Pose& pose) {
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
}  // namespace

GravitySource SourceOf(int entity, const GravityField& field, const space3d::Mat4& world) { return Placed(entity, field, PoseOf(world)); }

GravitySource SourceOf(int entity, const GravityField& field, const space2d::Mat3& world) {
    GravitySource s = Placed(entity, field, PoseOf(world));
    s.flat = true;
    s.scale.z = std::min(s.scale.x, s.scale.y);  // (奥行きの大きさは無い: 円の半径が x と y の大きい方で決まるように)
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
        if (!placed || !t.activeInHierarchy) continue;
        const game_production::Component* c = e.FindComponent(type);
        if (!c || !c->Known()) continue;
        const auto& field = *static_cast<const GravityField*>(c->value.Get());
        if (!field.enabled) continue;
        out.push_back(place.flat ? SourceOf(e.data.id, field, place.world2) : SourceOf(e.data.id, field, place.world3));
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
    if (s.field.reach != GravityReach::Everywhere) Outline(dims, pose, s.flat, range);
    // 向きの矢印: 範囲の中の 6 つの点 (軸の上の 0.7 の所。2D は平面の中の 4 つ) と中心 (形「向き」だけ)。
    const float size = std::max(s.flat ? std::max(extent.x, extent.y) : MaxOf(extent), 0.01f);
    std::vector<Vec3> at;
    for (int k = 0; k < (s.flat ? 2 : 3); ++k) {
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
        const Vec3 side = s.flat ? Vec3{0, 0, 1} : std::fabs(dir.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};  // (2D: 平面の中の矢じり)
        Vec3 n{dir.y * side.z - dir.z * side.y, dir.z * side.x - dir.x * side.z, dir.x * side.y - dir.y * side.x};
        n = Mul(n, 1 / std::max(Len(n), kTiny));
        const Vec3 back = Sub(tip, Mul(dir, size * 0.06f));
        arrows.push_back({tip, Add(back, Mul(n, size * 0.04f))});
        arrows.push_back({tip, Sub(back, Mul(n, size * 0.04f))});
    }
}

}  // namespace rm::physics
