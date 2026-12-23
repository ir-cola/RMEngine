#include "rm_engine/effects/runtime/EffectShapes.h"

#include <algorithm>
#include <cmath>

namespace rm::effects {

namespace {

constexpr float kPi = 3.14159265358979f;

Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Scale(Vec3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Length(Vec3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
Vec3 Column(const space3d::Mat4& m, int c) { return {m.m[c][0], m.m[c][1], m.m[c][2]}; }
// 長さ 1 に (0 の向き: そのまま)。
Vec3 Unit(Vec3 a) {
    const float l = Length(a);
    return l > 0 ? Scale(a, 1 / l) : a;
}

void Put(std::vector<ShapeVertex>& out, Vec3 p, float u, float v, const Color& c) {
    out.push_back({{p.x, p.y, p.z}, {u, v}, {c.r, c.g, c.b, c.a}});
}

// 四角 (a b c d は反時計回り) を三角形 2 つで。
void Quad(std::vector<ShapeVertex>& out, Vec3 a, Vec3 b, Vec3 c, Vec3 d, const float uv[4][2], const Color& ca, const Color& cb, const Color& cc,
          const Color& cd) {
    Put(out, a, uv[0][0], uv[0][1], ca);
    Put(out, b, uv[1][0], uv[1][1], cb);
    Put(out, c, uv[2][0], uv[2][1], cc);
    Put(out, a, uv[0][0], uv[0][1], ca);
    Put(out, c, uv[2][0], uv[2][1], cc);
    Put(out, d, uv[3][0], uv[3][1], cd);
}

// 形の面の 2 つの軸 (長さは置き場所の大きさを含む: カメラを向く形は置き場所の X の長さで)。
void PlaneAxes(const ShapeState& s, Vec3 right, Vec3 up, Vec3& ax, Vec3& ay) {
    switch (s.facing) {
        case Facing::Flat:
            ax = Column(s.place, 0);
            ay = Scale(Column(s.place, 2), -1);  // (上から見て絵の上が奥: -Z)
            return;
        case Facing::Object:
            ax = Column(s.place, 0);
            ay = Column(s.place, 1);
            return;
        case Facing::Camera: break;
    }
    const float k = Length(Column(s.place, 0));
    ax = Scale(Unit(right), k);
    ay = Scale(Unit(up), k);
}

}  // namespace

space3d::Mat4 ItemOffset(const EffectItem& item) {
    space3d::Transform t;
    t.position = item.offset;
    t.rotation = item.rotation;
    return space3d::LocalMatrix(t);
}

std::optional<ShapeState> SampleShape(const EffectItem& item, float t, const space3d::Mat4& base) {
    if (!item.enabled || item.kind == ItemKind::Particle) return std::nullopt;
    const std::optional<float> u = ItemProgress(item, t);
    if (!u) return std::nullopt;
    ShapeState s;
    s.kind = item.kind;
    s.facing = item.facing;
    s.shape = item.shape;
    s.blend = item.blend;
    s.image = item.image;
    s.place = base * ItemOffset(item);
    s.color = Sample(item.color, *u);
    s.size = std::max(Sample(item.size, *u), 0.f);
    s.spin = Sample(item.spin, *u);
    s.radius = std::max(Sample(item.radius, *u), 0.f);
    s.width = std::max(Sample(item.width, *u), 0.f);
    s.height = std::max(Sample(item.height, *u), 0.f);
    s.softness = std::clamp(item.softness, 0.f, 1.f);
    s.segments = std::clamp(item.segments, 3, 256);
    return s;
}

void AppendShape(const ShapeState& s, Vec3 right, Vec3 up, std::vector<ShapeVertex>& out) {
    if (!(s.color.a > 0)) return;
    Vec3 ax, ay;
    PlaneAxes(s, right, up, ax, ay);
    const Vec3 center = Column(s.place, 3);
    const Color c = s.color;
    if (s.kind == ItemKind::Board) {
        if (!(s.size > 0)) return;
        // 面の中で spin 度回した 2 つの軸 (半分の大きさ)。
        const float a = s.spin * kPi / 180, cs = std::cos(a), sn = std::sin(a), h = s.size / 2;
        const Vec3 x = Scale(Add(Scale(ax, cs), Scale(ay, sn)), h);
        const Vec3 y = Scale(Add(Scale(ax, -sn), Scale(ay, cs)), h);
        const Vec3 p0 = Add(center, Scale(Add(x, y), -1)), p1 = Add(center, Add(x, Scale(y, -1))), p2 = Add(center, Add(x, y)),
                   p3 = Add(center, Add(Scale(x, -1), y));
        static constexpr float uv[4][2] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
        Quad(out, p0, p1, p2, p3, uv, c, c, c, c);
        return;
    }
    if (s.kind != ItemKind::Ring || !(s.radius > 0)) return;
    const int n = std::clamp(s.segments, 3, 256);
    const bool tube = s.height > 0 && s.facing != Facing::Camera;
    if (!tube && !(s.width > 0)) return;
    // 筒の伸びる向き: 面の法線 (寝かせる: +Y・物の向き: +Z)。
    const Vec3 along = tube ? (s.facing == Facing::Flat ? Column(s.place, 1) : Column(s.place, 2)) : Vec3{};
    const float inner = std::max(s.radius - s.width / 2, 0.f), outer = s.radius + s.width / 2;
    for (int i = 0; i < n; ++i) {
        const float u0 = static_cast<float>(i) / static_cast<float>(n), u1 = static_cast<float>(i + 1) / static_cast<float>(n);
        const float a0 = u0 * 2 * kPi, a1 = u1 * 2 * kPi;
        const Vec3 d0 = Add(Scale(ax, std::cos(a0)), Scale(ay, std::sin(a0)));
        const Vec3 d1 = Add(Scale(ax, std::cos(a1)), Scale(ay, std::sin(a1)));
        const float uv[4][2] = {{u0, 0}, {u1, 0}, {u1, 1}, {u0, 1}};
        if (tube) {
            const Vec3 b0 = Add(center, Scale(d0, s.radius)), b1 = Add(center, Scale(d1, s.radius));
            const Vec3 top = Scale(along, s.height);
            const Color fade = c.Alpha(0);  // (上へ行くほど薄く)
            Quad(out, b0, b1, Add(b1, top), Add(b0, top), uv, c, c, fade, fade);
        } else {
            Quad(out, Add(center, Scale(d0, inner)), Add(center, Scale(d1, inner)), Add(center, Scale(d1, outer)), Add(center, Scale(d0, outer)), uv, c,
                 c, c, c);
        }
    }
}

}  // namespace rm::effects
