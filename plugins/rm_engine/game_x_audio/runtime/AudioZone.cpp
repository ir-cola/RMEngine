#include "rm_engine/game_x_audio/runtime/AudioZone.h"

#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace rm::game_x_audio {

float ZoneWeight(ZoneShape shape, Vec3 local, Vec3 size, float radius, float blend, bool flat) {
    if (!std::isfinite(local.x) || !std::isfinite(local.y) || !std::isfinite(local.z)) return 0.f;
    if (flat) local.z = 0;
    float depth = 0;  // 範囲の中へ入った深さ (外: 負)
    if (shape == ZoneShape::Sphere) {
        const float r = std::max(0.f, std::isfinite(radius) ? radius : 0.f);
        depth = r - std::sqrt(local.x * local.x + local.y * local.y + local.z * local.z);
    } else {
        const float hx = std::max(0.f, size.x) * 0.5f, hy = std::max(0.f, size.y) * 0.5f, hz = std::max(0.f, size.z) * 0.5f;
        depth = std::min(hx - std::abs(local.x), hy - std::abs(local.y));
        if (!flat) depth = std::min(depth, hz - std::abs(local.z));
    }
    if (depth < 0) return 0.f;
    if (!(blend > 0)) return 1.f;
    return std::clamp(depth / blend, 0.f, 1.f);
}

namespace {

namespace gp = game_production;

template <class T>
const T* TransformIn(const gp::SceneEntity& e) {
    const gp::Component* c = e.FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<const T*>(c->value.Get()) : nullptr;
}

// 一番上の親から `self` まで、T の Transform を並べる (持たない親は飛ばす。めぐる親子でも止まる)。
template <class T>
std::vector<const T*> ChainOf(const gp::Scene& scene, const gp::SceneEntity& self) {
    std::vector<const T*> chain;
    size_t steps = 0;
    for (const gp::SceneEntity* e = &self; e && steps++ <= scene.Entities().size(); e = scene.Find(e->data.parent)) {
        if (const T* t = TransformIn<T>(*e)) chain.push_back(t);
    }
    std::reverse(chain.begin(), chain.end());
    return chain;
}

float Finite(float v, float fallback) { return std::isfinite(v) ? v : fallback; }

}  // namespace

bool ZonePlaceOf(const gp::Scene& scene, int entity, ZonePlace& out) {
    const gp::SceneEntity* self = scene.Find(entity);
    if (!self) return false;
    out = {};
    if (TransformIn<space3d::Transform>(*self)) {
        space3d::Mat4 m;
        for (const space3d::Transform* t : ChainOf<space3d::Transform>(scene, *self)) m = space3d::WorldMatrix(m, *t);
        out.center = space3d::TransformPoint(m, {0, 0, 0});
        const Vec3 x = space3d::TransformDirection(m, {1, 0, 0}), y = space3d::TransformDirection(m, {0, 1, 0}), z = space3d::TransformDirection(m, {0, 0, 1});
        out.scale = {space3d::Length(x), space3d::Length(y), space3d::Length(z)};
        out.axisX = space3d::Normalize(x);
        out.axisY = space3d::Normalize(y);
        out.axisZ = space3d::Normalize(z);
        return true;
    }
    if (TransformIn<space2d::Transform2D>(*self)) {
        space2d::Mat3 m;
        for (const space2d::Transform2D* t : ChainOf<space2d::Transform2D>(scene, *self)) m = space2d::WorldMatrix(m, *t);
        const Vec2 c = space2d::TransformPoint(m, {0, 0});
        const Vec2 x = space2d::TransformDirection(m, {1, 0}), y = space2d::TransformDirection(m, {0, 1});
        const Vec2 nx = space2d::Normalize(x), ny = space2d::Normalize(y);
        out.center = {c.x, c.y, 0};
        out.axisX = {nx.x, nx.y, 0};
        out.axisY = {ny.x, ny.y, 0};
        out.scale = {space2d::Length(x), space2d::Length(y), 1};
        out.flat = true;
        return true;
    }
    return false;
}

bool IsFlatEntity(const gp::Scene& scene, int entity) {
    const gp::SceneEntity* e = scene.Find(entity);
    return e && !TransformIn<space3d::Transform>(*e) && TransformIn<space2d::Transform2D>(*e);
}

float ZoneWeightAt(const AudioZone& zone, const ZonePlace& place, Vec3 listener) {
    const Vec3 d{listener.x - place.center.x, listener.y - place.center.y, place.flat ? 0.f : listener.z - place.center.z};
    const Vec3 local{space3d::Dot(d, place.axisX), space3d::Dot(d, place.axisY), place.flat ? 0.f : space3d::Dot(d, place.axisZ)};
    const Vec3 s = place.scale;
    const Vec3 size{zone.size.x * s.x, zone.size.y * s.y, zone.size.z * s.z};
    const float most = place.flat ? std::max(s.x, s.y) : std::max({s.x, s.y, s.z});
    const float strength = std::clamp(Finite(zone.strength, 0.f), 0.f, 1.f);
    return strength * ZoneWeight(zone.shape, local, size, Finite(zone.radius, 0.f) * most, Finite(zone.blend, 0.f), place.flat);
}

}  // namespace rm::game_x_audio
