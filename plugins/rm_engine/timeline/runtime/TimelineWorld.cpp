#include "rm_engine/timeline/runtime/TimelineWorld.h"

#include "base/Log.h"
#include "platform/Shell.h"
#include "rm_engine/tween/runtime/TweenTarget.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace rm::timeline {

using game_production::Scene;
using game_production::SceneEntity;
using game_production::SystemContext;
using tween::TweenChannel;
using tween::TweenValue;

namespace {

std::vector<Contributed<tween::TweenTargetInfo>> Targets(const RuntimeRegistry* registry) {
    return registry ? registry->Contributions<tween::TweenTargetInfo>(tween::kTweenTargetPoint) : std::vector<Contributed<tween::TweenTargetInfo>>{};
}
std::vector<Contributed<tween::TweenMoverInfo>> Movers(const RuntimeRegistry* registry) {
    return registry ? registry->Contributions<tween::TweenMoverInfo>(tween::kTweenMoverPoint) : std::vector<Contributed<tween::TweenMoverInfo>>{};
}

std::optional<MotionValue> ReadTween(Scene& scene, const RuntimeRegistry* registry, int entity) {
    for (const auto& t : Targets(registry)) {
        if (!t.item->read) continue;
        TweenValue p, r, s;
        if (!t.item->read(scene, entity, TweenChannel::Position, p)) continue;
        if (!t.item->read(scene, entity, TweenChannel::Rotation, r)) continue;
        if (!t.item->read(scene, entity, TweenChannel::Scale, s)) continue;
        return MotionValue{{p.v[0], p.v[1], p.v[2]}, {r.v[0], r.v[1], r.v[2]}, {s.v[0], s.v[1], s.v[2]}};
    }
    return std::nullopt;
}

void WriteTween(Scene& scene, const RuntimeRegistry* registry, int entity, const MotionValue& v, unsigned which) {
    for (const auto& t : Targets(registry)) {
        if (!t.item->read || !t.item->write) continue;
        TweenValue probe;
        if (!t.item->read(scene, entity, TweenChannel::Position, probe)) continue;  // この空間の物ではない
        if (which & 1) t.item->write(scene, entity, TweenChannel::Position, {{v.position.x, v.position.y, v.position.z, 0}});
        if (which & 2) t.item->write(scene, entity, TweenChannel::Rotation, {{v.rotation.x, v.rotation.y, v.rotation.z, 0}});
        if (which & 4) t.item->write(scene, entity, TweenChannel::Scale, {{v.scale.x, v.scale.y, v.scale.z, 0}});
        return;
    }
}

const MotionAccess kTweenAccess{&ReadTween, &WriteTween};

unsigned WhichOf(const TimelineTrack& t) { return (t.position ? 1u : 0u) | (t.rotation ? 2u : 0u) | (t.scale ? 4u : 0u); }

std::string NameOf(const Scene& scene, int entity) {
    const SceneEntity* e = scene.Find(entity);
    return e ? e->data.name : std::string();
}

// 名前でさがす (最初の物。階層の順)。
int FindByName(const Scene& scene, const std::string& name) {
    if (name.empty()) return 0;
    for (const auto& t : scene.TreeOrder()) {
        if (t.entity->data.name == name) return t.entity->data.id;
    }
    return 0;
}

}  // namespace

const MotionAccess& TweenMotionAccess() { return kTweenAccess; }

std::vector<int> ResolveRoles(const Scene& scene, const TimelineFile& file, const Director& director, int directorEntity) {
    std::vector<int> out(file.tracks.size(), 0);
    for (size_t i = 0; i < file.tracks.size(); ++i) {
        const TimelineTrack& t = file.tracks[i];
        if (t.role.empty()) {
            if (t.kind == TrackKind::Event) out[i] = directorEntity;
            continue;
        }
        const uint64_t bound = BoundEntity(director, t.role);
        if (bound != 0 && bound <= static_cast<uint64_t>(Scene::kMaxId) && scene.Find(static_cast<int>(bound))) {
            out[i] = static_cast<int>(bound);
            continue;
        }
        out[i] = FindByName(scene, t.role);
    }
    return out;
}

std::map<int, RestValue> ReadRest(Scene& scene, const RuntimeRegistry* registry, const MotionAccess& access, const TimelineFile& file,
                                  const std::vector<int>& entityOf) {
    std::map<int, RestValue> rest;
    for (size_t i = 0; i < file.tracks.size() && i < entityOf.size(); ++i) {
        const int e = entityOf[i];
        if (e == 0 || rest.count(e)) continue;
        const SceneEntity* se = scene.Find(e);
        if (!se) continue;
        RestValue r;
        r.active = se->data.active;
        if (access.read) r.motion = access.read(scene, registry, e);
        rest[e] = r;
    }
    return rest;
}

void ApplyAt(Scene& scene, const RuntimeRegistry* registry, const MotionAccess& access, const TimelineFile& file, float t,
             const std::vector<int>& entityOf, const std::map<int, RestValue>& rest, std::unordered_set<int>* touched) {
    for (size_t i = 0; i < file.tracks.size() && i < entityOf.size(); ++i) {
        const TimelineTrack& track = file.tracks[i];
        const int e = entityOf[i];
        if (track.mute || e == 0) continue;
        SceneEntity* se = scene.Find(e);
        if (!se) continue;
        switch (track.kind) {
            case TrackKind::Motion: {
                const unsigned which = WhichOf(track);
                if (which == 0 || !access.write) break;
                const std::optional<MotionValue> sampled = SampleMotion(track.keys, t);
                if (!sampled) break;
                MotionValue value = *sampled;
                if (track.space == MotionSpace::Relative) {
                    const auto r = rest.find(e);
                    if (r == rest.end() || !r->second.motion) break;  // 基準が無い
                    value = ApplySpace(track.space, *sampled, *r->second.motion);
                }
                access.write(scene, registry, e, value, which);
                if (touched) touched->insert(e);
                break;
            }
            case TrackKind::Active:
                se->data.active = ActiveAt(track.spans, t);
                if (touched) touched->insert(e);
                break;
            case TrackKind::Event: break;
        }
    }
}

// --- TimelineWorld -----------------------------------------------------------------------------------

void TimelineWorld::Tell(const std::string& key, const std::string& text) {
    if (told_.insert(key).second) log::Warn("タイムライン: {}", text);
}

TimelineWorld::Playback* TimelineWorld::Find(int entity) {
    for (Playback& p : playbacks_) {
        if (p.entity == entity) return &p;
    }
    return nullptr;
}
const TimelineWorld::Playback* TimelineWorld::Find(int entity) const {
    for (const Playback& p : playbacks_) {
        if (p.entity == entity) return &p;
    }
    return nullptr;
}

TimelineWorld::Playback* TimelineWorld::Ensure(Scene& scene, int entity) {
    if (Playback* p = Find(entity)) return p;
    const SceneEntity* e = scene.Find(entity);
    if (!e) return nullptr;
    const game_production::Component* c = e->FindComponent(reflect::TypeOf<Director>().name);
    if (!c || !c->Known()) return nullptr;
    Playback p;
    p.entity = entity;
    p.ref = static_cast<const Director*>(c->value.Get())->timeline;
    playbacks_.push_back(std::move(p));
    return &playbacks_.back();
}

bool TimelineWorld::Play(Scene& scene, int entity, const AssetRef* other) {
    Playback* p = Ensure(scene, entity);
    if (!p) return false;
    if (other && !other->Empty() && !(*other == p->ref)) {
        p->ref = *other;
        p->overridden = true;
        p->file.reset();
        p->failed = false;
        p->time = 0;
        p->begun = false;
    } else if (other && !other->Empty()) {
        p->time = 0;  // 同じものを差し替え: 始めから
        p->begun = false;
    }
    if (p->file && p->time >= LengthOf(*p->file)) {
        p->time = 0;  // 終わっていれば始めから
        p->begun = false;
    }
    if (!p->playing && p->time == 0) p->fresh = true;
    p->playing = true;
    return true;
}

bool TimelineWorld::Pause(Scene& scene, int entity) {
    Playback* p = Ensure(scene, entity);
    if (!p) return false;
    p->playing = false;
    return true;
}

bool TimelineWorld::Stop(Scene& scene, int entity) {
    Playback* p = Ensure(scene, entity);
    if (!p) return false;
    p->playing = false;
    p->time = 0;
    p->seek.reset();
    p->skip = false;
    p->begun = false;  // 次に流すときに、その時の値を始めの値にする
    return true;
}

bool TimelineWorld::Seek(Scene& scene, int entity, float seconds) {
    Playback* p = Ensure(scene, entity);
    if (!p) return false;
    p->seek = std::isfinite(seconds) ? std::max(0.f, seconds) : 0.f;
    p->skip = false;
    return true;
}

bool TimelineWorld::Skip(Scene& scene, int entity) {
    Playback* p = Ensure(scene, entity);
    if (!p) return false;
    p->skip = true;
    p->seek.reset();
    return true;
}

float TimelineWorld::Time(int entity) const {
    const Playback* p = Find(entity);
    return p ? p->time : 0.f;
}
float TimelineWorld::Length(int entity) const {
    const Playback* p = Find(entity);
    return p && p->file ? LengthOf(*p->file) : 0.f;
}
bool TimelineWorld::Playing(int entity) const {
    const Playback* p = Find(entity);
    return p && p->playing;
}

bool TimelineWorld::Load(SystemContext& ctx, Playback& p) {
    if (p.file) return true;
    if (p.failed) return false;
    const std::string who = NameOf(ctx.scene, p.entity);
    if (p.ref.Empty()) {
        p.failed = true;
        Tell(std::format("none:{}", p.entity), std::format("「{}」の部品「タイムラインを流す」にタイムラインがありません", who));
        return false;
    }
    // 書き出したゲーム: 入れたままのバイト列。エディター: プロジェクトのファイル。
    std::optional<std::string> bytes = ctx.assets && ctx.assets->bytes ? ctx.assets->bytes(p.ref) : std::nullopt;
    if (!bytes && ctx.assets && ctx.assets->file) {
        std::string readError;
        if (const auto file = ctx.assets->file(p.ref); !file.empty()) bytes = platform::ReadFileBytes(file, &readError);
    }
    if (!bytes) {
        p.failed = true;
        Tell(std::format("missing:{}", p.ref.guid), std::format("「{}」のタイムラインのファイルが見つかりません", who));
        return false;
    }
    std::string err;
    std::optional<TimelineFile> f = ReadTimeline(*bytes, &err);
    if (!f) {
        p.failed = true;
        Tell(std::format("bad:{}", p.ref.guid), std::format("「{}」のタイムラインを読めません: {}", who, err));
        return false;
    }
    p.file = std::make_shared<const TimelineFile>(std::move(*f));
    p.name = ctx.assets->name ? ctx.assets->name(p.ref) : std::string();  // TimelineDone の e.text
    return true;
}

void TimelineWorld::Begin(SystemContext& ctx, Playback& p, const Director& d) {
    p.entityOf = ResolveRoles(ctx.scene, *p.file, d, p.entity);
    for (size_t i = 0; i < p.entityOf.size(); ++i) {
        const TimelineTrack& t = p.file->tracks[i];
        if (p.entityOf[i] == 0 && !t.mute && !(t.kind == TrackKind::Event && t.role.empty())) {
            Tell(std::format("role:{}:{}", p.entity, t.role), std::format("「{}」のタイムラインの役「{}」の物がありません (割り当てか、同じ名前の物)",
                                                                       NameOf(ctx.scene, p.entity), t.role));
        }
    }
    p.rest = ReadRest(ctx.scene, ctx.registry, *access_, *p.file, p.entityOf);
    // 位置・回転を動かす物: 剛体はキネマティックに (Tween と同じ口)。
    const auto movers = Movers(ctx.registry);
    for (size_t i = 0; i < p.entityOf.size(); ++i) {
        const TimelineTrack& t = p.file->tracks[i];
        const int e = p.entityOf[i];
        if (e == 0 || t.mute || t.kind != TrackKind::Motion || !(t.position || t.rotation) || t.keys.empty()) continue;
        bool allowed = true;
        for (const auto& m : movers) {
            if (m.item->allow && !m.item->allow(ctx.scene, e)) allowed = false;
        }
        if (!allowed) continue;
        if (p.moving.insert(e).second) {
            for (const auto& m : movers) {
                if (m.item->begin) m.item->begin(ctx.scene, e);
            }
        }
    }
    p.begun = true;
    log::Info("タイムライン: 「{}」が「{}」を流し始めました (トラック {} 本)", NameOf(ctx.scene, p.entity), p.name, p.file->tracks.size());
}

void TimelineWorld::Release(SystemContext& ctx, Playback& p) {
    const auto movers = Movers(ctx.registry);
    for (const int e : p.moving) {
        if (!ctx.scene.Find(e)) continue;
        for (const auto& m : movers) {
            if (m.item->end) m.item->end(ctx.scene, e);
        }
    }
    p.moving.clear();
}

void TimelineWorld::Restore(SystemContext& ctx, Playback& p) {
    for (const auto& [e, r] : p.rest) {
        SceneEntity* se = ctx.scene.Find(e);
        if (!se) continue;
        se->data.active = r.active;
        if (r.motion && access_->write) access_->write(ctx.scene, ctx.registry, e, *r.motion, 7);
    }
}

void TimelineWorld::Send(SystemContext& ctx, Playback& p, float from, float to, bool includeStart) {
    if (!ctx.events) return;
    for (size_t i = 0; i < p.file->tracks.size() && i < p.entityOf.size(); ++i) {
        const TimelineTrack& t = p.file->tracks[i];
        if (t.kind != TrackKind::Event || t.mute || p.entityOf[i] == 0) continue;
        for (const size_t k : EventsCrossed(t.events, from, to, includeStart)) {
            const TimelineEvent& ev = t.events[k];
            ctx.events->push_back({p.entityOf[i], ev.name, ev.number, ev.text, p.entity});
        }
    }
}

void TimelineWorld::Advance(SystemContext& ctx) {
    Scene& scene = ctx.scene;
    // 新しい部品: Play で始める物を始める。部品の欄のタイムラインが変わった物は読み直す。
    game_production::ForEachComponent(scene, reflect::TypeOf<Director>().name, [&](SceneEntity& e, game_production::Component& c) {
        const Director& d = *static_cast<const Director*>(c.value.Get());
        Playback* p = Find(e.data.id);
        if (!p) {
            Playback n;
            n.entity = e.data.id;
            n.ref = d.timeline;
            n.playing = d.playOnStart;
            n.fresh = d.playOnStart;
            playbacks_.push_back(std::move(n));
            return;
        }
        if (!p->overridden && !(p->ref == d.timeline)) {
            p->ref = d.timeline;
            p->file.reset();
            p->failed = false;
            p->begun = false;
            p->time = 0;
        }
    });
    std::erase_if(playbacks_, [&](const Playback& p) { return !scene.Find(p.entity); });

    for (Playback& p : playbacks_) {
        if (p.release) {
            p.release = false;
            Release(ctx, p);
        }
        const bool wants = p.playing || p.seek || p.skip;
        if (!wants) continue;
        SceneEntity* owner = scene.Find(p.entity);
        const game_production::Component* c = owner ? owner->FindComponent(reflect::TypeOf<Director>().name) : nullptr;
        if (!c || !c->Known()) continue;
        const Director& d = *static_cast<const Director*>(c->value.Get());
        if (!Load(ctx, p)) {
            p.playing = false;
            p.seek.reset();
            p.skip = false;
            continue;
        }
        if (!p.begun) Begin(ctx, p, d);
        const float length = LengthOf(*p.file);
        const bool loop = d.afterEnd == AfterEnd::Loop;
        bool finished = false;
        if (p.skip) {
            // 飛ばす: 最後へ。飛ばした分のイベントを順に送る (ゲームの進みが狂わない)。
            Send(ctx, p, p.time, length, p.fresh);
            p.time = length;
            p.skip = false;
            p.fresh = false;
            finished = true;
        } else if (p.seek) {
            p.time = std::min(*p.seek, length);  // イベントは送らない
            p.seek.reset();
            p.fresh = false;
            if (p.playing && !loop && p.time >= length) finished = true;
        } else if (p.playing) {
            const float from = p.time;
            const TimeStep s = StepTime(from, ctx.dt, length, loop);
            if (s.wraps > 0) {
                Send(ctx, p, from, length, p.fresh);
                for (int w = 1; w < s.wraps && w < 4; ++w) Send(ctx, p, 0, length, true);  // 1 フレームに何周も (とても長いフレーム)
                Send(ctx, p, 0, s.time, true);
            } else {
                Send(ctx, p, from, s.time, p.fresh);
            }
            p.fresh = false;
            p.time = s.time;
            finished = s.finished;
        }
        ApplyAt(scene, ctx.registry, *access_, *p.file, p.time, p.entityOf, p.rest);
        if (finished) {
            p.playing = false;
            if (d.afterEnd == AfterEnd::Restore) Restore(ctx, p);
            Release(ctx, p);
            if (ctx.events) ctx.events->push_back({p.entity, kTimelineDoneEvent, 0, p.name, p.entity});
            log::Info("タイムライン: 「{}」の「{}」が終わりました", NameOf(scene, p.entity), p.name);
        }
    }
}

namespace {
constexpr char kWorldKey[] = "rm_engine.timeline.world";
}  // namespace

TimelineWorld& TimelineWorldOf(Scene& scene) { return scene.PlayState<TimelineWorld>(kWorldKey); }
const TimelineWorld* FindTimelineWorld(const Scene& scene) { return scene.FindPlayState<TimelineWorld>(kWorldKey); }

void RunTimeline(SystemContext& ctx) { TimelineWorldOf(ctx.scene).Advance(ctx); }

}  // namespace rm::timeline
