#include "rm_engine/physics/runtime/ShapeLines.h"

#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Gravity.h"
#include "rm_engine/physics/runtime/OneWay.h"
#include "rm_engine/physics/runtime/OneWayLines.h"
#include "rm_engine/physics/runtime/Shapes.h"

#include <algorithm>
#include <unordered_map>
#include <vector>

namespace rm::physics {

namespace {

using game_production::DebugDraw;
using game_production::DebugSpace;
using game_production::Scene;
using game_production::SceneEntity;

template <class T>
const T* Find(const SceneEntity& e) {
    const game_production::Component* c = e.FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

}  // namespace

void ShapeLines(const Scene& scene, std::span<const int> selection, bool all, const ShapeLineColors& colors, DebugDraw& out) {
    if (!all && selection.empty()) return;
    std::unordered_map<int, EntityPlace> places;
    std::vector<Segment> segments;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const SceneEntity& e = *t.entity;
        const auto parent = places.find(e.data.parent);
        EntityPlace p;
        const bool placed = PlaceUnder(e, parent != places.end() ? &parent->second : nullptr, p);
        places[e.data.id] = p;
        if (!placed) continue;
        if (!all && std::find(selection.begin(), selection.end(), e.data.id) == selection.end()) continue;
        const DebugSpace space = p.flat ? DebugSpace::Space2D : DebugSpace::Space3D;
        auto draw = [&](bool trigger) {
            const Color color = !t.activeInHierarchy ? colors.inactive : trigger ? colors.trigger : colors.collider;
            for (const Segment& s : segments) out.Add(space, s.a, s.b, color, 0);
            segments.clear();
        };
        if (p.flat) {
            const Pose pose = PoseOf(p.world2);
            if (const Collider2D* c = Find<Collider2D>(e)) {
                Outline(DimsOf(*c, pose.scale, &e), pose, true, segments);
                if (c->oneWay && !c->trigger) OneWayArrowFlat(PointsOf(segments), OneWayUpWorld(JointFrameOf(p), c->oneWayUp), segments);
                draw(c->trigger);
            }
            if (const Character* c = Find<Character>(e)) {  // (2D のキャラクター: 立っている)
                Pose upright;
                upright.position = pose.position;
                Outline(DimsOf(*c), upright, true, segments);
                draw(false);
            }
            continue;
        }
        const Pose pose = PoseOf(p.world3);
        if (const Collider* c = Find<Collider>(e)) {
            const ShapeDims dims = DimsOf(*c, pose.scale);
            Outline(dims, pose, false, segments);
            if (c->oneWay && !c->trigger) {
                std::vector<Vec3> points = PointsOf(segments);
                // (メッシュの形は線を持たない: 形の中心から、長さの上限で。turn は回転だけ: 点として回してよい)
                if (points.empty()) points.push_back(JointAdd(pose.position, space3d::TransformPoint(pose.turn, dims.offset)));
                OneWayArrow3D(points, OneWayUpWorld(JointFrameOf(p), c->oneWayUp), segments);
            }
            draw(c->trigger);
        }
        if (const Character* c = Find<Character>(e)) {
            Pose upright;  // キャラクターは回転に関係なく立っている (拡縮もしない)
            upright.position = pose.position;
            Outline(DimsOf(*c), upright, false, segments);
            draw(false);
        }
    }
}

void GravityFieldLines(const Scene& scene, std::span<const int> selection, bool all, const GravityLineColors& colors, DebugDraw& out) {
    if (!all && selection.empty()) return;
    std::unordered_map<int, EntityPlace> places;
    std::vector<Segment> range, arrows;
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const SceneEntity& e = *t.entity;
        const auto parent = places.find(e.data.parent);
        EntityPlace p;
        const bool placed = PlaceUnder(e, parent != places.end() ? &parent->second : nullptr, p);
        places[e.data.id] = p;
        if (!placed) continue;
        const GravityField* field = Find<GravityField>(e);
        if (!field) continue;
        if (!all && std::find(selection.begin(), selection.end(), e.data.id) == selection.end()) continue;
        range.clear(), arrows.clear();
        GravityLines(p.flat ? SourceOf(e.data.id, *field, p.world2) : SourceOf(e.data.id, *field, p.world3), range, arrows);  // (切ってある場も線は出す)
        const bool off = !t.activeInHierarchy || !field->enabled;
        const DebugSpace space = p.flat ? DebugSpace::Space2D : DebugSpace::Space3D;
        for (const Segment& g : range) out.Add(space, g.a, g.b, off ? colors.inactive : colors.range, 0);
        for (const Segment& g : arrows) out.Add(space, g.a, g.b, off ? colors.inactive : colors.arrow, 0);
    }
}

}  // namespace rm::physics
