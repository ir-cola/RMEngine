// つなぎ 道 × ナビ (docs/NAVIGATION.md 18-4): 道に沿って動く床を、横から見るナビの「乗れる動く床」にする。
// 床の道を前もって細かくたどり (道の物の今のワールドの枠で)、上の面の真ん中が通る所を網に渡す。網はその横の足場を乗り場にし、
// 動く者は乗り場で床を待って乗る (game_x_navigation の NavWorld)。床の向きは変わらない前提 (回る床も、上の面は道の始めの形で見る)。
// 分岐・合流は見ない (「道」の道だけ)。

#include "rm_engine/path_x_navigation/runtime/Register.h"

#include "rm_engine/game_x_navigation/runtime/Components.h"
#include "rm_engine/game_x_navigation/runtime/NavScene.h"
#include "rm_engine/paths/runtime/PathComponents.h"
#include "rm_engine/paths/runtime/PathMath.h"
#include "rm_engine/paths/runtime/PathWorld.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Shapes.h"

#include <algorithm>
#include <cmath>

namespace rm::path_x_navigation {

namespace {

using game_production::Scene;
using game_production::SceneEntity;
using game_x_navigation::NavPlatform;
using game_x_navigation::Worlds;

constexpr float kTrackStep = 0.25f;  // 道をたどる細かさ (長さ)
constexpr size_t kMaxTrack = 4000;   // 1 つの床の点の数の上限 (長い道は粗く)

template <class T>
const T* PartOf(const SceneEntity& e) {
    const game_production::Component* c = e.FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

space2d::Mat3 FlatWorld(const Worlds& worlds, int entity) {
    const auto it = worlds.find(entity);
    return game_x_navigation::Unlift(it != worlds.end() ? it->second : space3d::Mat4{});
}

void PlatformPrint(const Scene& scene, const Worlds& worlds, const game_production::AssetAccess*, const std::unordered_set<int>&, navigation::Hasher& h) {
    // (床そのものは動くので、床の位置ではなく、網に渡す物 (道・上の面) を数える)
    std::vector<NavPlatform> platforms;
    CollectPlatforms(scene, worlds, platforms);
    for (const NavPlatform& p : platforms) {
        h.Int(p.entity);
        h.Int(p.closed ? 1 : 0);
        h.Int(p.ride ? 1 : 0);
        for (const float f : {p.half, p.top.x, p.top.y}) h.Float(f);
        for (const Vec2 q : p.track) h.Float(q.x), h.Float(q.y);
    }
}

void CollectFor(const game_x_navigation::NavSourceContext&, std::vector<game_x_navigation::NavShape>&) {}  // (形は差し出さない: 動く床だけ)

}  // namespace

bool Moves(const SceneEntity& e) {
    const physics::Collider2D* c = PartOf<physics::Collider2D>(e);
    return c && !c->trigger && PartOf<path::PathFollower>(e);
}

void CollectPlatforms(const Scene& scene, const Worlds& worlds, std::vector<NavPlatform>& out) {
    for (const game_production::TreeEntry& t : scene.TreeOrder()) {
        const SceneEntity& e = *t.entity;
        if (!t.activeInHierarchy || !Moves(e)) continue;
        const path::PathFollower& f = *PartOf<path::PathFollower>(e);
        const SceneEntity* owner = f.path.Empty() ? nullptr : scene.Find(static_cast<int>(f.path.id));
        const path::Path* road = owner ? PartOf<path::Path>(*owner) : nullptr;
        if (!road) continue;
        const path::PathLine line = path::BakePath(*road, true);
        if (!line.Valid()) continue;
        // 道の物のワールドの枠 (平面)。
        const space2d::Mat3 m = FlatWorld(worlds, owner->data.id);
        const path::PathFrame frame{{m.tx, m.ty, 0}, {m.a, m.b, 0}, {m.c, m.d, 0}, {0, 0, 1}};
        // 上の面 (物の原点から。拡大率は掛け、回転は見ない)。
        const physics::Collider2D& c = *PartOf<physics::Collider2D>(e);
        const physics::ShapeDims d = physics::DimsOf(c, physics::PoseOf(FlatWorld(worlds, e.data.id)).scale, &e);
        using Kind = physics::ShapeDims::Kind;
        float halfWidth = d.kind == Kind::Box ? d.half.x : d.radius;
        float halfHeight = d.kind == Kind::Box ? d.half.y : d.kind == Kind::Capsule ? d.halfHeight + d.radius : d.radius;
        if (d.kind == Kind::Polygon) {  // (直角三角形・台形・図形: 原点からの横の広がりと、一番上)
            halfWidth = halfHeight = 0;
            for (const Vec2& q : d.polygon) halfWidth = std::max(halfWidth, std::fabs(q.x)), halfHeight = std::max(halfHeight, q.y);
        }
        NavPlatform p;
        p.entity = e.data.id;
        p.closed = line.closed;
        p.half = std::max(halfWidth, 0.f);
        p.top = {d.offset.x, d.offset.y + halfHeight};
        const game_x_navigation::NavMovingFloor* floor = PartOf<game_x_navigation::NavMovingFloor>(e);
        p.ride = !floor || floor->ride;
        const float step = std::max(kTrackStep, line.length / static_cast<float>(kMaxTrack));
        const int count = std::max(1, static_cast<int>(std::ceil(line.length / step)));
        for (int k = 0; k <= count; ++k) {
            if (line.closed && k == count) break;  // (輪: 最後は最初と同じ)
            const float dist = std::min(line.length, static_cast<float>(k) * step);
            const Vec3 at = path::FollowerPoseAt(f, line, frame, true, dist).position;
            p.track.push_back({at.x + p.top.x, at.y + p.top.y});
        }
        out.push_back(std::move(p));
    }
}

bool PlatformMoving(Scene& scene, int entity) {
    const SceneEntity* e = scene.Find(entity);
    const path::PathFollower* f = e ? PartOf<path::PathFollower>(*e) : nullptr;
    if (!f) return true;  // (この口の床ではない)
    const bool playing = f->started ? f->playing : f->playOnStart;  // (道がまだ 1 度も動かしていない刻み: Play で始めるか)
    return playing && f->speed != 0;
}

void RegisterRuntime(RuntimeRegistry& registry) {
    // 焼く物「動く床」(2D): 形は差し出さず、動く物 (足場に入れない) と動く床だけ。
    static const game_x_navigation::NavSourceInfo kPlatforms{
        .id = "platforms",
        .name = "動く床",
        .space = "2d",
        .collect = &CollectFor,
        .fingerprint = &PlatformPrint,
        .moves = &Moves,
        .platforms = &CollectPlatforms,
        .platformMoving = &PlatformMoving,
    };
    registry.Contribute(game_x_navigation::kNavSourcePoint, kPlatforms);
}

}  // namespace rm::path_x_navigation

RM_RUNTIME_ENTRY(rm_engine, path_x_navigation, rm::path_x_navigation::RegisterRuntime)
