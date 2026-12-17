#include "rm_engine/particles_x_physics/runtime/Register.h"

#include "core/reflect/Reflect.h"
#include "rm_engine/game_x_particles/runtime/CollisionShapes.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Shapes.h"
#include "rm_engine/space3d/runtime/View.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace rm::particles_x_physics {

namespace {

using particles::CollisionShape;
using particles::CollisionType;
using space3d::Mat4;

void Put(float (&to)[3], Vec3 v) {
    to[0] = v.x;
    to[1] = v.y;
    to[2] = v.z;
}

// 回転の 1 列 (m[列][行]): エンティティの軸の 1 つをワールドで表したもの (長さ 1)。
Vec3 Column(const Mat4& m, int c) { return {m.m[c][0], m.m[c][1], m.m[c][2]}; }

}  // namespace

void GatherShapes(const game_production::Scene& scene, const std::function<const Mat4*(int)>& world, std::vector<CollisionShape>& out) {
    // 物理が物体を作る時と同じ形 (physics::DimsOf / PoseOf: 同じ大きさ、同じ最小値、キャラクターは
    // 立たせて回さず拡縮もしない - そこに 1 度だけ書いてある、2026-11-19)。
    const std::string collider = reflect::TypeOf<physics::Collider>().name, character = reflect::TypeOf<physics::Character>().name,
                      collider2 = reflect::TypeOf<physics::Collider2D>().name;
    auto add = [&](const physics::ShapeDims& d, const physics::Pose& pose) {
        CollisionShape s{};
        Put(s.axisX, Column(pose.turn, 0));
        Put(s.axisY, Column(pose.turn, 1));
        Put(s.axisZ, Column(pose.turn, 2));
        const Vec3 at = space3d::TransformDirection(pose.turn, d.offset);
        Put(s.center, {pose.position.x + at.x, pose.position.y + at.y, pose.position.z + at.z});
        switch (d.kind) {
            case physics::ShapeDims::Kind::Box:
                s.type = CollisionType::Box;
                s.sizeX = d.half.x;
                s.sizeY = d.half.y;
                s.sizeZ = d.half.z;
                break;
            case physics::ShapeDims::Kind::Sphere:
                s.type = CollisionType::Sphere;
                s.sizeX = d.radius;
                break;
            case physics::ShapeDims::Kind::Capsule:
                s.type = CollisionType::Capsule;
                s.sizeX = d.radius;
                s.sizeY = d.halfHeight;
                break;
            case physics::ShapeDims::Kind::Cylinder:  // (粒には円柱が無い: それを囲む箱で当てる)
            case physics::ShapeDims::Kind::Cone: {    // (円錐も。楕円は X と Z の半径)
                const Vec2 r = physics::RadiiOf(d);
                s.type = CollisionType::Box;
                s.sizeX = r.x;
                s.sizeY = d.halfHeight;
                s.sizeZ = r.y;
                break;
            }
            case physics::ShapeDims::Kind::Pyramid:  // (四角錐も: 囲む箱)
                s.type = CollisionType::Box;
                s.sizeX = d.half.x;
                s.sizeY = d.half.y;
                s.sizeZ = d.half.z;
                break;
            case physics::ShapeDims::Kind::Mesh: return;  // (メッシュの形はモデルのもの: ここでは扱わない)
            case physics::ShapeDims::Kind::Polygon: return;  // (平面の形: 3D のコライダーには無い)
        }
        out.push_back(s);
    };
    // 平面の形 (コライダー (2D)、2026-12-14): 2D の絵の粒は奥行きにも散るので、奥 (Z) へ kFlatDepth まで伸ばす。
    // 円は Z に沿った長いカプセル (= 円柱)、カプセルは箱と 2 つの円、多角形 (直角三角形・半円・台形・凸の多角形) は
    // それを囲む箱 (3D の円錐と同じく、粒には多角形の形が無い)。
    using game_x_particles::kFlatDepth;
    auto addFlat = [&](const physics::ShapeDims& d, const physics::Pose& pose) {
        const Vec3 ax = Column(pose.turn, 0), ay = Column(pose.turn, 1);
        const auto at = [&](Vec2 local) {  // エンティティから見た平面の点 -> ワールド
            const Vec3 o = space3d::TransformDirection(pose.turn, {d.offset.x + local.x, d.offset.y + local.y, 0});
            return Vec3{pose.position.x + o.x, pose.position.y + o.y, 0};
        };
        const auto box = [&](Vec2 center, Vec2 half) {
            CollisionShape s{};
            s.type = CollisionType::Box;
            Put(s.axisX, ax);
            Put(s.axisY, ay);
            Put(s.axisZ, {0, 0, 1});
            Put(s.center, at(center));
            s.sizeX = half.x;
            s.sizeY = half.y;
            s.sizeZ = kFlatDepth;
            out.push_back(s);
        };
        const auto circle = [&](Vec2 center, float radius) {
            CollisionShape s{};
            s.type = CollisionType::Capsule;  // (線は axisY: 奥行きの向き)
            Put(s.axisX, ax);
            Put(s.axisY, {0, 0, 1});
            Put(s.axisZ, {-ay.x, -ay.y, -ay.z});
            Put(s.center, at(center));
            s.sizeX = radius;
            s.sizeY = kFlatDepth;
            out.push_back(s);
        };
        switch (d.kind) {
            case physics::ShapeDims::Kind::Box: box({0, 0}, {d.half.x, d.half.y}); break;
            case physics::ShapeDims::Kind::Sphere: circle({0, 0}, d.radius); break;
            case physics::ShapeDims::Kind::Capsule:
                box({0, 0}, {d.radius, d.halfHeight});
                circle({0, d.halfHeight}, d.radius);
                circle({0, -d.halfHeight}, d.radius);
                break;
            case physics::ShapeDims::Kind::Polygon: {
                if (d.polygon.size() < 3) return;  // (形なし)
                Vec2 lo = d.polygon[0], hi = d.polygon[0];
                for (const Vec2& p : d.polygon) lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)}, hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
                box({(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f}, {std::max((hi.x - lo.x) * 0.5f, 0.001f), std::max((hi.y - lo.y) * 0.5f, 0.001f)});
                break;
            }
            default: break;
        }
    };
    for (const game_production::SceneEntity& e : scene.Entities()) {
        const Mat4* w = world ? world(e.data.id) : nullptr;
        if (!w) continue;
        const physics::Pose pose = physics::PoseOf(*w);
        for (const game_production::Component& comp : e.components) {
            if (!comp.Known()) continue;
            if (comp.type == collider) {
                const auto& c = *static_cast<const physics::Collider*>(comp.value.Get());
                if (!c.trigger) add(physics::DimsOf(c, pose.scale), pose);
            } else if (comp.type == collider2) {
                const auto& c = *static_cast<const physics::Collider2D*>(comp.value.Get());
                if (!c.trigger) addFlat(physics::DimsOf(c, pose.scale, &e), pose);
            } else if (comp.type == character) {
                physics::Pose upright;
                upright.position = pose.position;
                add(physics::DimsOf(*static_cast<const physics::Character*>(comp.value.Get())), upright);
            }
        }
    }
}

particles::GravityFieldGpu GpuFieldOf(const physics::GravitySource& s) {
    using physics::GravityShape;
    particles::GravityFieldGpu g{};
    Put(g.position, s.position);
    Put(g.axisX, s.x);
    Put(g.axisY, s.y);
    Put(g.axisZ, s.z);
    switch (s.field.shape) {
        case GravityShape::Direction: g.shape = particles::GravityFieldShape::Direction; break;
        case GravityShape::Point:
        case GravityShape::Surface: g.shape = particles::GravityFieldShape::Point; break;  // (面: 中心の点へ)
        case GravityShape::Line: g.shape = particles::GravityFieldShape::Line; break;
        case GravityShape::Outward:
            g.shape = s.field.outwardFrom == physics::GravityOutwardFrom::Point ? particles::GravityFieldShape::OutwardPoint
                                                                                : particles::GravityFieldShape::OutwardLine;
            break;
    }
    switch (s.field.reach) {
        case physics::GravityReach::Sphere: g.reach = particles::GravityFieldReach::Sphere; break;
        case physics::GravityReach::Box: g.reach = particles::GravityFieldReach::Box; break;
        case physics::GravityReach::Capsule: g.reach = particles::GravityFieldReach::Capsule; break;
        case physics::GravityReach::Everywhere: g.reach = particles::GravityFieldReach::Everywhere; break;
    }
    g.falloff = s.field.falloff == physics::GravityFalloff::InverseSquare ? 1u : 0u;
    g.work = s.field.work == physics::GravityWork::Pull ? 1u : 0u;
    Put(g.direction, physics::DirectionOf(s));
    g.strength = s.field.strength;
    const physics::GravityReachSize size = physics::ReachSizeOf(s);
    Put(g.half, size.half);
    g.radius = size.radius;
    g.priority = s.field.priority;
    g.blend = s.field.blend == physics::GravityBlend::Distance ? 1u : s.field.blend == physics::GravityBlend::Add ? 2u : 0u;
    g.edgeBlend = s.field.edgeBlend;
    g.edgeRatio = s.field.edgeRatio;
    g.flat = s.flat ? 1u : 0u;
    return g;
}

std::vector<particles::GravityFieldGpu> GpuFieldsOf(std::span<const physics::GravitySource> sources) {
    std::vector<const physics::GravitySource*> order;
    for (const physics::GravitySource& s : sources) {
        if (s.field.enabled) order.push_back(&s);
    }
    // (GravityAt と同じ: 優先度が大きい → 範囲のある。同じ組の中の近い順はシェーダーが粒ごとに選ぶ)
    auto ranged = [](const physics::GravitySource* s) { return s->field.reach != physics::GravityReach::Everywhere; };
    std::stable_sort(order.begin(), order.end(), [&](const physics::GravitySource* a, const physics::GravitySource* b) {
        if (a->field.priority != b->field.priority) return a->field.priority > b->field.priority;
        return ranged(a) && !ranged(b);
    });
    if (order.size() > particles::kMaxGravityFields) order.resize(particles::kMaxGravityFields);
    std::vector<particles::GravityFieldGpu> out;
    out.reserve(order.size());
    for (const physics::GravitySource* s : order) out.push_back(GpuFieldOf(*s));
    return out;
}

void GatherGravity(const game_production::Scene& scene, const std::function<const Mat4*(int)>& world, std::vector<particles::GravityFieldGpu>& out) {
    std::vector<physics::GravitySource> sources = physics::GravitySourcesOf(scene);
    std::erase_if(sources, [&](const physics::GravitySource& s) { return !world || !world(s.entity); });
    for (const particles::GravityFieldGpu& g : GpuFieldsOf(sources)) out.push_back(g);
}

void RegisterRuntime(RuntimeRegistry& registry) {
    static const game_x_particles::CollisionShapesInfo kShapes{&GatherShapes, &GatherGravity};
    registry.Contribute(game_x_particles::kCollisionShapesPoint, kShapes);
}

}  // namespace rm::particles_x_physics

RM_RUNTIME_ENTRY(rm_engine, particles_x_physics, rm::particles_x_physics::RegisterRuntime)
