#include "rm_engine/audio_x_physics/runtime/Register.h"

#include "core/reflect/Reflect.h"
#include "rm_engine/game_x_audio/runtime/SoundRay.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"

#include <algorithm>
#include <cmath>

namespace rm::audio_x_physics {

float SoundPassOf(const game_production::Scene& scene, int entity) {
    const game_production::SceneEntity* e = scene.Find(entity);
    if (!e) return 0.f;
    if (const game_production::Component* c = e->FindComponent(reflect::TypeOf<physics::Collider>().name); c && c->Known()) {
        return std::clamp(static_cast<const physics::Collider*>(c->value.Get())->soundPass, 0.f, 1.f);
    }
    if (const game_production::Component* c = e->FindComponent(reflect::TypeOf<physics::Collider2D>().name); c && c->Known()) {
        return std::clamp(static_cast<const physics::Collider2D*>(c->value.Get())->soundPass, 0.f, 1.f);
    }
    return 0.f;
}

bool HoldsListener(const game_production::Scene& scene, int entity, int listener) {
    if (entity == 0 || listener == 0) return false;
    int at = listener;
    for (int steps = 0; at != 0 && steps < 256; ++steps) {  // (壊れた親のめぐりでも止まる)
        if (at == entity) return true;
        const game_production::SceneEntity* e = scene.Find(at);
        if (!e) return false;
        at = e->data.parent;
    }
    return false;
}

float PassAlong(game_production::Scene& scene, Vec3 from, Vec3 to, int ignore, int listener) {
    const physics::PhysicsWorld* world = physics::FindWorldOf(scene);  // (まだ物理が動いていない: 何も無い)
    if (!world) return 1.f;
    const Vec3 d{to.x - from.x, to.y - from.y, to.z - from.z};
    const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (!(len > 1e-4f) || !std::isfinite(len)) return 1.f;
    const Vec3 dir{d.x / len, d.y / len, d.z / len};
    constexpr float kPast = 0.01f;  // 当たった面の少し先から続ける
    float pass = 1.f;
    Vec3 at = from;
    float left = len;
    int skip = ignore;
    for (int i = 0; i < kMaxWalls && pass > 0.001f && left > 0; ++i) {
        const auto hit = world->Raycast(at, dir, left, skip);
        if (!hit) break;
        if (!HoldsListener(scene, hit->entity, listener)) pass *= SoundPassOf(scene, hit->entity);
        const float step = hit->distance + kPast;
        at = {at.x + dir.x * step, at.y + dir.y * step, at.z + dir.z * step};
        left -= step;
        skip = hit->entity;  // (同じ物の裏側の面にもう一度当たらない)
    }
    return std::clamp(pass, 0.f, 1.f);
}

void RegisterRuntime(RuntimeRegistry& registry) {
    static const game_x_audio::SoundRayInfo kRay{&PassAlong};
    registry.Contribute(game_x_audio::kSoundRayPoint, kRay);
}

}  // namespace rm::audio_x_physics

RM_RUNTIME_ENTRY(rm_engine, audio_x_physics, rm::audio_x_physics::RegisterRuntime)
