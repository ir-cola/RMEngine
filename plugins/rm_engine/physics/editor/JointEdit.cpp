#include "rm_engine/physics/editor/JointEdit.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace rm::physics {

namespace {

constexpr float kDegToRad = std::numbers::pi_v<float> / 180.f;
constexpr float kArcStep = 7.5f;   // 円弧の 1 区間 (度)
constexpr int kArcMost = 48;
constexpr float kTail = 0.35f;     // 軸の矢印の、つなぐ点より後ろの長さ (size の割合)
constexpr float kHead = 0.2f;      // 矢じりの長さ (size の割合)
constexpr float kFan = 0.8f;       // 扇・円すいの半径 (size の割合)
constexpr float kTick = 0.15f;     // スライダーの範囲の端の印 (size の割合)
constexpr float kZigzag = 0.12f;   // ばねのジグザグの幅 (size の割合)
constexpr int kTeeth = 8;

float Distance(Vec3 a, Vec3 b) {
    const Vec3 d = JointSub(a, b);
    return std::sqrt(JointDot(d, d));
}

// `v` の、`n` (長さ 1) に垂直な部分。
Vec3 Flatten(Vec3 v, Vec3 n) { return JointSub(v, JointMul(n, JointDot(v, n))); }

bool HasAxis(JointKind k) { return k == JointKind::Hinge || k == JointKind::Ball || k == JointKind::Slider; }

}  // namespace

std::optional<EntityPlace> PlaceOfEntity(const game_production::Scene& scene, int entity) {
    const game_production::SceneEntity* e = entity != 0 ? scene.Find(entity) : nullptr;
    if (!e) return std::nullopt;
    std::vector<const game_production::SceneEntity*> chain;
    for (const game_production::SceneEntity* x = e; x && chain.size() <= scene.Entities().size(); x = scene.Find(x->data.parent)) chain.push_back(x);
    std::reverse(chain.begin(), chain.end());
    EntityPlace p;
    bool placed = false;
    for (size_t i = 0; i < chain.size(); ++i) {
        const EntityPlace up = p;
        placed = PlaceUnder(*chain[i], i == 0 ? nullptr : &up, p) || placed;
    }
    // (自分が位置を持たなくても、親が持っていれば親の所にいる)
    if (!placed) return std::nullopt;
    return p;
}

JointFrame JointFrameOf(const EntityPlace& place) {
    if (place.flat) {
        const space2d::Mat3& m = place.world2;
        return {{m.tx, m.ty, 0}, {m.a, m.b, 0}, {m.c, m.d, 0}, {0, 0, 1}};
    }
    const space3d::Mat4& m = place.world3;
    return {{m.m[3][0], m.m[3][1], m.m[3][2]}, {m.m[0][0], m.m[0][1], m.m[0][2]}, {m.m[1][0], m.m[1][1], m.m[1][2]}, {m.m[2][0], m.m[2][1], m.m[2][2]}};
}

int JointOtherId(const Joint& joint) {
    return joint.other.id <= static_cast<uint64_t>(std::numeric_limits<int>::max()) ? static_cast<int>(joint.other.id) : 0;
}

const Joint* JointOn(const game_production::Scene& scene, int entity, int nth) {
    const game_production::SceneEntity* e = entity != 0 && nth >= 0 ? scene.Find(entity) : nullptr;
    const game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<Joint>().name, static_cast<size_t>(nth)) : nullptr;
    return c && c->Known() ? static_cast<const Joint*>(c->value.Get()) : nullptr;
}

std::vector<JointRef> ShownJoints(const game_production::Scene& scene, std::span<const int> selection) {
    std::vector<JointRef> out;
    const std::string_view type = reflect::TypeOf<Joint>().name;
    for (const int id : selection) {
        const game_production::SceneEntity* e = scene.Find(id);
        if (!e || std::any_of(out.begin(), out.end(), [&](const JointRef& r) { return r.entity == id; })) continue;
        const size_t count = e->CountComponents(type);
        for (size_t n = 0; n < count; ++n) {
            if (JointOn(scene, id, static_cast<int>(n))) out.push_back({id, static_cast<int>(n)});
        }
    }
    return out;
}

Vec3 RotateAround(Vec3 v, Vec3 axis, float degrees) {
    // ロドリゲスの回転の式: v cosθ + (k × v) sinθ + k (k·v)(1 - cosθ)。
    const float t = degrees * kDegToRad;
    const float c = std::cos(t), s = std::sin(t);
    return JointAdd(JointAdd(JointMul(v, c), JointMul(JointCross(axis, v), s)), JointMul(axis, JointDot(axis, v) * (1.f - c)));
}

Vec3 PerpendicularTo(Vec3 axis) {
    // 軸と一番向きの違う座標軸との外積。
    const Vec3 pick = std::fabs(axis.x) < 0.6f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    return JointNormalized(JointCross(axis, pick)).value_or(Vec3{0, 0, 1});
}

std::vector<Vec3> ArcPoints(Vec3 center, Vec3 axis, Vec3 from, float radius, float fromDeg, float toDeg) {
    std::vector<Vec3> out;
    if (!std::isfinite(fromDeg) || !std::isfinite(toDeg) || !std::isfinite(radius)) return out;
    if (toDeg < fromDeg) std::swap(fromDeg, toDeg);
    toDeg = std::min(toDeg, fromDeg + 360.f);
    const int steps = std::clamp(static_cast<int>(std::ceil((toDeg - fromDeg) / kArcStep)), 1, kArcMost);
    out.reserve(static_cast<size_t>(steps) + 1);
    for (int i = 0; i <= steps; ++i) {
        const float d = fromDeg + (toDeg - fromDeg) * static_cast<float>(i) / static_cast<float>(steps);
        out.push_back(JointAdd(center, JointMul(RotateAround(from, axis, d), radius)));
    }
    return out;
}

std::vector<Vec3> ZigzagPoints(Vec3 a, Vec3 b, Vec3 side, float width, int teeth) {
    const Vec3 d = JointSub(b, a);
    const float len = std::sqrt(JointDot(d, d));
    const auto dir = JointNormalized(d);
    // 横の向き: `side` の、線に垂直な部分 (線と同じ向き: 線に垂直などれか)。
    const Vec3 across = dir ? JointNormalized(Flatten(side, *dir)).value_or(PerpendicularTo(*dir)) : Vec3{0, 0, 0};
    if (!dir || teeth < 1 || !(width > 0) || !(len > 1e-6f)) return {a, b};
    std::vector<Vec3> out;
    out.reserve(static_cast<size_t>(teeth) * 2 + 3);
    out.push_back(a);
    const float lead = 0.1f;  // (端の 1 割はまっすぐ)
    const int turns = teeth * 2;
    out.push_back(JointAdd(a, JointMul(d, lead)));
    for (int i = 0; i < turns; ++i) {
        const float t = lead + (1.f - 2.f * lead) * (static_cast<float>(i) + 0.5f) / static_cast<float>(turns);
        out.push_back(JointAdd(JointAdd(a, JointMul(d, t)), JointMul(across, (i % 2 == 0 ? 1.f : -1.f) * width)));
    }
    out.push_back(JointAdd(a, JointMul(d, 1.f - lead)));
    out.push_back(b);
    return out;
}

JointPose MakeJointPose(const Joint& joint, const JointFrame& self, bool flat, const std::optional<JointFrame>& other) {
    JointPose p;
    p.kind = joint.kind;
    p.flat = flat;
    p.self = self;
    p.other = other;
    p.anchor = ToWorldPoint(self, joint.anchor);
    p.otherAnchor = other ? ToWorldPoint(*other, joint.otherAnchor) : joint.otherAnchor;
    p.limit = joint.limit;
    p.limitMin = joint.limitMin;
    p.limitMax = joint.limitMax;
    p.coneAngle = joint.coneAngle;
    const Vec3 sideways = ToWorldDirection(self, {1, 0, 0}).value_or(Vec3{1, 0, 0});
    if (flat && joint.kind != JointKind::Slider) {
        p.axis = {0, 0, 1};  // (2D のヒンジ・玉: いつも奥行き)
    } else {
        std::optional<Vec3> axis = ToWorldDirection(self, joint.axis);
        if (flat && axis) axis = JointNormalized({axis->x, axis->y, 0});  // (2D のスライダー: 平面の中)
        p.axis = axis.value_or(flat ? Vec3{sideways.x, sideways.y, 0} : Vec3{0, 1, 0});
        p.axis = JointNormalized(p.axis).value_or(Vec3{1, 0, 0});
    }
    // 扇の 0 度: つなぐ点から、この物の真ん中へ (軸に垂直な部分)。重なっている: この物の横 (X)。
    p.arm = JointNormalized(Flatten(JointSub(self.origin, p.anchor), p.axis))
                .value_or(JointNormalized(Flatten(sideways, p.axis)).value_or(PerpendicularTo(p.axis)));
    return p;
}

std::optional<JointPose> PoseInScene(const game_production::Scene& scene, int entity, const Joint& joint) {
    const std::optional<EntityPlace> self = PlaceOfEntity(scene, entity);
    if (!self) return std::nullopt;
    std::optional<JointFrame> other;
    if (const int o = JointOtherId(joint); o != 0 && o != entity) {
        if (const std::optional<EntityPlace> op = PlaceOfEntity(scene, o)) other = JointFrameOf(*op);
    }
    return MakeJointPose(joint, JointFrameOf(*self), self->flat, other);
}

void JointLines(const JointPose& p, float size, Vec3 view, std::vector<JointLine>& out) {
    if (!(size > 0) || !std::isfinite(size)) return;
    auto add = [&](Vec3 a, Vec3 b, JointLinePart part) { out.push_back({a, b, part}); };
    auto polyline = [&](const std::vector<Vec3>& pts, JointLinePart part) {
        for (size_t i = 0; i + 1 < pts.size(); ++i) add(pts[i], pts[i + 1], part);
    };
    constexpr float kSame = 1e-5f;
    // この物の真ん中 → つなぐ点 (離れているとき: どの物の点か分かるように)。
    if (Distance(p.self.origin, p.anchor) > kSame) add(p.self.origin, p.anchor, JointLinePart::Link);
    if (p.kind == JointKind::Spring) {
        // ばね: つなぐ点 → 相手の点のジグザグ。相手の点 → 相手の真ん中 (薄く)。
        const Vec3 side = p.flat ? Vec3{0, 0, 1} : view;
        polyline(ZigzagPoints(p.anchor, p.otherAnchor, JointCross(side, JointSub(p.otherAnchor, p.anchor)), size * kZigzag, kTeeth),
                 JointLinePart::Spring);
        if (p.other && Distance(p.other->origin, p.otherAnchor) > kSame) add(p.otherAnchor, p.other->origin, JointLinePart::Link);
    } else if (p.other) {
        add(p.anchor, p.other->origin, JointLinePart::Link);
    }
    if (!HasAxis(p.kind)) return;
    // 軸の矢印 (2D のヒンジ・玉は奥行きなので描かない)。
    if (!(p.flat && p.kind != JointKind::Slider)) {
        const Vec3 tip = JointAdd(p.anchor, JointMul(p.axis, size));
        add(JointSub(p.anchor, JointMul(p.axis, size * kTail)), tip, JointLinePart::Axis);
        const Vec3 back = JointSub(tip, JointMul(p.axis, size * kHead));
        const Vec3 u = p.flat ? JointNormalized(JointCross({0, 0, 1}, p.axis)).value_or(PerpendicularTo(p.axis)) : PerpendicularTo(p.axis);
        add(tip, JointAdd(back, JointMul(u, size * kHead * 0.5f)), JointLinePart::Axis);
        add(tip, JointSub(back, JointMul(u, size * kHead * 0.5f)), JointLinePart::Axis);
        if (!p.flat) {
            const Vec3 v = JointCross(p.axis, u);
            add(tip, JointAdd(back, JointMul(v, size * kHead * 0.5f)), JointLinePart::Axis);
            add(tip, JointSub(back, JointMul(v, size * kHead * 0.5f)), JointLinePart::Axis);
        }
    }
    const float r = size * kFan;
    auto fan = [&](float fromDeg, float toDeg) {
        const std::vector<Vec3> arc = ArcPoints(p.anchor, p.axis, p.arm, r, fromDeg, toDeg);
        if (arc.empty()) return;
        add(p.anchor, arc.front(), JointLinePart::Limit);
        polyline(arc, JointLinePart::Limit);
        add(arc.back(), p.anchor, JointLinePart::Limit);
        add(p.anchor, JointAdd(p.anchor, JointMul(p.arm, r)), JointLinePart::Link);  // (今の向き = 0 度)
    };
    switch (p.kind) {
        case JointKind::Hinge:
            if (p.limit) fan(p.limitMin, p.limitMax);
            break;
        case JointKind::Ball: {
            const float cone = std::clamp(p.coneAngle, 0.f, 180.f);
            if (!(cone > 0)) break;
            if (p.flat) {  // (平面では玉もヒンジと同じ: 今の向きから ± 円すいの角度)
                fan(-cone, cone);
                break;
            }
            // 円すい: 軸から `cone` 傾けた向きの輪と、つなぐ点からの 4 本。
            const Vec3 u = PerpendicularTo(p.axis);
            const float c = std::cos(cone * kDegToRad), s = std::sin(cone * kDegToRad);
            const Vec3 center = JointAdd(p.anchor, JointMul(p.axis, r * c));
            const std::vector<Vec3> ring = ArcPoints(center, p.axis, u, r * s, 0, 360);
            polyline(ring, JointLinePart::Limit);
            for (const float d : {0.f, 90.f, 180.f, 270.f}) {
                add(p.anchor, JointAdd(center, JointMul(RotateAround(u, p.axis, d), r * s)), JointLinePart::Limit);
            }
            break;
        }
        case JointKind::Slider: {
            if (!p.limit) break;
            const Vec3 a = JointAdd(p.anchor, JointMul(p.axis, std::min(p.limitMin, p.limitMax)));
            const Vec3 b = JointAdd(p.anchor, JointMul(p.axis, std::max(p.limitMin, p.limitMax)));
            add(a, b, JointLinePart::Limit);
            const Vec3 u = p.flat ? JointNormalized(JointCross({0, 0, 1}, p.axis)).value_or(PerpendicularTo(p.axis)) : PerpendicularTo(p.axis);
            for (const Vec3 end : {a, b}) add(JointSub(end, JointMul(u, size * kTick)), JointAdd(end, JointMul(u, size * kTick)), JointLinePart::Limit);
            break;
        }
        default:
            break;
    }
}

Vec3 HandleWorld(const JointPose& pose, bool otherEnd) { return otherEnd ? pose.otherAnchor : pose.anchor; }

std::optional<Vec3> HandleLocal(const JointPose& pose, bool otherEnd, Vec3 world) {
    if (!otherEnd) return ToLocalPoint(pose.self, world);
    if (pose.other) return ToLocalPoint(*pose.other, world);
    return world;
}

std::optional<JointPlacement> JointFromCurrentPlace(const Joint& joint, const JointFrame& self, const std::optional<JointFrame>& other) {
    JointPlacement out;
    if (joint.kind == JointKind::Spring) {
        const Vec3 a = ToWorldPoint(self, joint.anchor);
        const Vec3 b = other ? ToWorldPoint(*other, joint.otherAnchor) : joint.otherAnchor;
        out.anchor = joint.anchor;
        out.otherAnchor = joint.otherAnchor;
        out.length = Distance(a, b);
        if (!std::isfinite(out.length)) return std::nullopt;
        return out;
    }
    const Vec3 mid = other ? JointMul(JointAdd(self.origin, other->origin), 0.5f) : self.origin;
    const std::optional<Vec3> anchor = ToLocalPoint(self, mid);
    const std::optional<Vec3> seen = other ? ToLocalPoint(*other, mid) : std::optional<Vec3>(mid);
    if (!anchor || !seen) return std::nullopt;
    out.anchor = *anchor;
    out.otherAnchor = *seen;
    out.length = joint.length;
    return out;
}

}  // namespace rm::physics
