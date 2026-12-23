#include "rm_engine/game_x_effects/runtime/EffectWorld.h"

#include "base/Log.h"
#include "rm_engine/game_production/runtime/LocalTime.h"
#include "rm_engine/game_x_effects/runtime/EffectSource.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace rm::game_x_effects {

namespace {

using game_production::Scene;
using game_production::SystemContext;

constexpr char kWorldKey[] = "rm_engine.game_x_effects.world";
constexpr float kUnknownLife = 5;  // 寿命の分からないエミッターの粒が消えるまでの目安 (秒)

std::string NameOf(const Scene& scene, int entity) {
    const game_production::SceneEntity* e = scene.Find(entity);
    return e ? e->data.name : std::string();
}

EffectSource* SourceOf(Scene& scene, int entity) {
    game_production::SceneEntity* e = scene.Find(entity);
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<EffectSource>().name) : nullptr;
    return c && c->Known() ? static_cast<EffectSource*>(c->value.Get()) : nullptr;
}

// エミッター 1 つの粒の寿命の一番長い値 (「はじめの値」の life の 2 つ目。分からない: kUnknownLife)。
float LifeOf(const particles::ParticleEmitter& e) {
    for (const particles::ParticleModule& m : e.modules) {
        if (!m.enabled || m.builtin != "initial") continue;
        float life = 1.5f;  // (組み込みの「はじめの値」の既定: 1 〜 1.5 秒)
        for (const particles::ParticleValue& v : m.values) {
            if (v.name == "life" && std::isfinite(v.y)) life = std::max(v.x, v.y);
        }
        return std::max(life, 0.f);
    }
    return kUnknownLife;
}

Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 Unit(Vec3 a) {
    const float l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
    return l > 0 ? Vec3{a.x / l, a.y / l, a.z / l} : Vec3{};
}

// +Y を `up` に向ける回転 (度。X → Y → Z の順)。
Vec3 RotationForUp(Vec3 up) {
    const Vec3 y = Unit(up);
    if (y.x == 0 && y.y == 0 && y.z == 0) return {};
    Vec3 x = Unit(Cross(y, std::abs(y.z) < 0.99f ? Vec3{0, 0, 1} : Vec3{1, 0, 0}));
    const Vec3 z = Cross(x, y);
    space3d::Mat4 m;
    m.m[0][0] = x.x, m.m[0][1] = x.y, m.m[0][2] = x.z;
    m.m[1][0] = y.x, m.m[1][1] = y.y, m.m[1][2] = y.z;
    m.m[2][0] = z.x, m.m[2][1] = z.y, m.m[2][2] = z.z;
    return space3d::EulerFromRotation(m);
}

}  // namespace

float ParticleTail(const particles::ParticleEffect& effect) {
    float own = 0, child = 0;
    for (const particles::ParticleEmitter& e : effect.emitters) {
        if (!e.enabled) continue;
        float life = particles::IsLine(e) ? 0.f : LifeOf(e);
        if (e.trail) life += std::max(e.trailTime, 0.f);
        if (particles::FromParentEvents(e)) child = std::max(child, life);
        else own = std::max(own, life);
    }
    return own + child;
}

EffectPlayback* EffectWorld::FindMut(int entity) {
    for (EffectPlayback& p : playbacks_) {
        if (p.entity == entity) return &p;
    }
    return nullptr;
}

const EffectPlayback* EffectWorld::Find(int entity) const {
    for (const EffectPlayback& p : playbacks_) {
        if (p.entity == entity) return &p;
    }
    return nullptr;
}

EffectPlayback& EffectWorld::Ensure(int entity) {
    if (EffectPlayback* p = FindMut(entity)) return *p;
    EffectPlayback p;
    p.entity = entity;
    playbacks_.push_back(std::move(p));
    return playbacks_.back();
}

bool EffectWorld::Play(Scene& scene, int entity) {
    if (!SourceOf(scene, entity)) return false;
    asked_.push_back(entity);
    return true;
}

bool EffectWorld::Stop(Scene& scene, int entity) {
    if (!SourceOf(scene, entity)) return false;
    stopAsked_.push_back(entity);
    return true;
}

int EffectWorld::Spawn(Scene& scene, const AssetRef& effect, Vec3 position, Vec3 up, int parent) {
    if (effect.Empty()) return 0;
    if (parent != 0 && !scene.Find(parent)) parent = 0;
    const int id = scene.Create("エフェクト (その場)", parent);
    if (!id) return 0;
    const reflect::TypeDesc& transformType = reflect::TypeOf<space3d::Transform>();
    const reflect::TypeDesc& sourceType = reflect::TypeOf<EffectSource>();
    if (!scene.Find(id)->FindComponent(transformType.name)) scene.AddComponent(id, transformType);
    scene.AddComponent(id, sourceType);
    game_production::SceneEntity* e = scene.Find(id);
    if (game_production::Component* c = e->FindComponent(transformType.name); c && c->Known()) {
        auto& t = *static_cast<space3d::Transform*>(c->value.Get());
        t.position = position;
        t.rotation = RotationForUp(up);
    }
    EffectSource* src = SourceOf(scene, id);
    if (!src) {
        scene.Delete(std::span<const int>(&id, 1));
        return 0;
    }
    src->effect = effect;
    src->playOnStart = true;
    src->spawned = true;
    return id;
}

void EffectWorld::Tell(const std::string& key, const std::string& text) {
    if (told_.insert(key).second) log::Warn("エフェクト: {}", text);
}

float EffectWorld::TailOf(SystemContext& ctx, const AssetRef& particle) {
    if (particle.Empty()) return 0;
    if (const auto it = tails_.find(particle.guid); it != tails_.end()) return it->second;
    float tail = kUnknownLife;
    if (const auto bytes = ctx.assets && ctx.assets->bytes ? ctx.assets->bytes(particle) : std::nullopt) {
        std::string err;
        if (const auto effect = particles::ReadEffect(*bytes, &err)) tail = ParticleTail(*effect);
    }
    tails_[particle.guid] = tail;
    return tail;
}

bool EffectWorld::Load(SystemContext& ctx, EffectPlayback& p) {
    const std::string who = NameOf(ctx.scene, p.entity);
    if (p.ref.Empty()) {
        Tell(std::format("empty:{}", p.entity), std::format("「{}」の部品「エフェクト」にエフェクトのファイルがありません", who));
        p.failed = true;
        return false;
    }
    const auto bytes = ctx.assets && ctx.assets->bytes ? ctx.assets->bytes(p.ref) : std::nullopt;
    if (!bytes) {
        Tell("missing:" + p.ref.guid, std::format("「{}」のエフェクト ({}) が見つかりません (消されたか、書き出しに入っていません)", who, p.ref.guid));
        p.failed = true;
        return false;
    }
    std::string err;
    auto effect = effects::ReadEffect(*bytes, &err);
    if (!effect) {
        Tell("bad:" + p.ref.guid, std::format("「{}」のエフェクト ({}) を読めません: {}", who, p.ref.guid, err));
        p.failed = true;
        return false;
    }
    p.length = effects::EffectLength(*effect);
    p.tail = 0;
    for (const effects::EffectItem& item : effect->items) {
        if (item.enabled && item.kind == effects::ItemKind::Particle) p.tail = std::max(p.tail, TailOf(ctx, item.particle));
    }
    p.effect = std::make_shared<const effects::Effect>(std::move(*effect));
    p.name = ctx.assets && ctx.assets->name ? ctx.assets->name(p.ref) : std::string();
    if (p.name.empty()) p.name = p.ref.guid;
    return true;
}

void EffectWorld::Advance(SystemContext& ctx) {
    Scene& scene = ctx.scene;
    const std::string type = reflect::TypeOf<EffectSource>().name;
    const game_production::LocalTimeReader local(scene);
    std::vector<int> seen, remove;
    game_production::ForEachComponent(scene, type, [&](game_production::SceneEntity& e, game_production::Component& c) {
        const auto& src = *static_cast<const EffectSource*>(c.value.Get());
        const int id = e.data.id;
        if (std::find(seen.begin(), seen.end(), id) != seen.end()) return;  // (1 つの物に 1 つ)
        seen.push_back(id);
        const bool fresh = FindMut(id) == nullptr;
        EffectPlayback& p = Ensure(id);
        p.spawned = src.spawned;
        if (fresh || !(p.ref == src.effect)) {
            const bool wasPlaying = p.playing;
            p.ref = src.effect;
            p.effect.reset();
            p.failed = false;
            p.done = false;
            p.time = 0;
            ++p.round;
            p.playing = fresh ? src.playOnStart : wasPlaying;
            p.stopped = false;
            p.logged = false;
        }
        // スクリプトの頼み。
        if (std::find(asked_.begin(), asked_.end(), id) != asked_.end()) {
            p.playing = true;
            p.stopped = false;
            p.done = false;
            p.time = 0;
            ++p.round;
            p.logged = false;
        }
        if (std::find(stopAsked_.begin(), stopAsked_.end(), id) != stopAsked_.end() && p.playing && !p.stopped) {
            p.stopped = true;
            p.stopAt = p.time;
        }
        if (!p.effect && !p.failed && p.playing) Load(ctx, p);
        if (!p.effect || !p.playing) return;
        if (!p.logged) {
            p.logged = true;
            log::Info("エフェクト: 「{}」が「{}」を出し始めました (材料 {} 個)", NameOf(scene, id), p.name, p.effect->items.size());
        }
        const float dt = ctx.dt * EffectRate(src, local(id));
        const bool loop = p.effect->loop && !p.spawned && !p.stopped;
        if (loop) {
            const effects::Stepped s = effects::StepTime(p.time, dt, p.length, true);
            p.time = s.time;
            p.round += static_cast<uint32_t>(s.wraps);
            return;
        }
        p.time += std::max(dt, 0.f);
        if (!p.done && !p.stopped && p.time >= p.length) {
            p.done = true;
            if (ctx.events && !p.spawned) ctx.events->push_back({id, kEffectDoneEvent, 0, p.name, id});  // (その場の物は送らない: 消える物のスクリプトは無い)
            log::Info("エフェクト: 「{}」の「{}」が終わりました", NameOf(scene, id), p.name);
        }
        const float end = (p.stopped ? std::min(p.stopAt, p.length) : p.length) + p.tail;
        if (p.time >= end) {
            p.playing = false;
            if (p.spawned) remove.push_back(id);
        }
    });
    asked_.clear();
    stopAsked_.clear();
    // シーンから居なくなった (消えた・切った) 物の分は忘れる。
    std::erase_if(playbacks_, [&](const EffectPlayback& p) { return std::find(seen.begin(), seen.end(), p.entity) == seen.end(); });
    if (!remove.empty()) {
        std::erase_if(playbacks_, [&](const EffectPlayback& p) { return std::find(remove.begin(), remove.end(), p.entity) != remove.end(); });
        scene.Delete(remove);
    }
}

EffectWorld& EffectWorldOf(Scene& scene) { return scene.PlayState<EffectWorld>(kWorldKey); }
const EffectWorld* FindEffectWorld(const Scene& scene) { return scene.FindPlayState<EffectWorld>(kWorldKey); }

void RunEffects(SystemContext& ctx) { EffectWorldOf(ctx.scene).Advance(ctx); }

}  // namespace rm::game_x_effects
