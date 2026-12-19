#include "rm_engine/tween/runtime/TweenWorld.h"

#include "base/Log.h"
#include "rm_engine/game_production/runtime/LocalTime.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>

namespace rm::tween {

using game_production::Scene;
using game_production::SceneEntity;

const char* ChannelName(TweenChannel channel) {
    switch (channel) {
        case TweenChannel::Position: return "move";
        case TweenChannel::Rotation: return "rotate";
        case TweenChannel::Scale: return "scale";
        case TweenChannel::Color: return "color";
    }
    return "";
}

const char* ChannelLabel(TweenChannel channel) {
    switch (channel) {
        case TweenChannel::Position: return "位置";
        case TweenChannel::Rotation: return "回転";
        case TweenChannel::Scale: return "大きさ";
        case TweenChannel::Color: return "色";
    }
    return "";
}

TweenRequest RequestOf(const Motion& m, int entity) {
    TweenRequest r;
    r.entity = entity;
    switch (m.what) {
        case MotionWhat::Position: r.channel = TweenChannel::Position; break;
        case MotionWhat::Rotation: r.channel = TweenChannel::Rotation; break;
        case MotionWhat::Scale: r.channel = TweenChannel::Scale; break;
        case MotionWhat::Color: r.channel = TweenChannel::Color; break;
    }
    if (r.channel == TweenChannel::Color) {
        r.value = {{m.color.r, m.color.g, m.color.b, m.color.a}};
    } else {
        r.value = {{m.value.x, m.value.y, m.value.z, 0}};
        r.mask = 0x7;
    }
    r.relative = m.how == MotionHow::By;
    r.timing = {m.seconds, CurveOf(m.ease), m.delay, m.loop, m.count};
    return r;
}

namespace {

std::string NameOf(const Scene& scene, int entity) {
    const SceneEntity* e = scene.Find(entity);
    return e ? e->data.name : std::string();
}

std::vector<Contributed<TweenTargetInfo>> Targets(const RuntimeRegistry* registry) {
    return registry ? registry->Contributions<TweenTargetInfo>(kTweenTargetPoint) : std::vector<Contributed<TweenTargetInfo>>{};
}
std::vector<Contributed<TweenMoverInfo>> Movers(const RuntimeRegistry* registry) {
    return registry ? registry->Contributions<TweenMoverInfo>(kTweenMoverPoint) : std::vector<Contributed<TweenMoverInfo>>{};
}

}  // namespace

void TweenWorld::Tell(const std::string& key, const std::string& text) {
    if (told_.insert(key).second) log::Warn("Tween: {}", text);
}

bool TweenWorld::Start(Scene& scene, const RuntimeRegistry* registry, const TweenRequest& request, std::string* why) {
    const SceneEntity* e = scene.Find(request.entity);
    if (!e) {
        if (why) *why = "その物はシーンにありません";
        return false;
    }
    // そのつまみを読める空間 (つなぎ) を探す。
    const TweenTargetInfo* target = nullptr;
    TweenValue now;
    for (const auto& t : Targets(registry)) {
        if (t.item->read && t.item->write && t.item->read(scene, request.entity, request.channel, now)) {
            target = t.item;
            break;
        }
    }
    if (!target) {
        if (why) {
            *why = request.channel == TweenChannel::Color
                       ? std::format("「{}」には色の付く部品 (メッシュ (3D モデル) かスプライト) がありません", e->data.name)
                       : std::format("「{}」には Transform (3D か 2D) がありません", e->data.name);
        }
        return false;
    }
    if (Moves(request.channel)) {
        for (const auto& m : Movers(registry)) {
            if (m.item->allow && !m.item->allow(scene, request.entity)) {
                if (why) *why = std::format("「{}」の位置と回転は Tween で動かせません", e->data.name);
                return false;
            }
        }
    }
    // 同じ物の同じつまみの前のものは、そこで止める (値はそのまま)。ほかのつまみは続く。
    std::erase_if(tracks_, [&](const Track& t) { return t.request.entity == request.entity && t.request.channel == request.channel; });
    Track t;
    t.request = request;
    t.target = target;
    tracks_.push_back(std::move(t));
    return true;
}

size_t TweenWorld::Stop(int entity) {
    return std::erase_if(tracks_, [&](const Track& t) { return t.request.entity == entity; });
}

bool TweenWorld::Playing(int entity) const {
    return std::any_of(tracks_.begin(), tracks_.end(), [&](const Track& t) { return t.request.entity == entity; });
}

size_t TweenWorld::PlayMotions(Scene& scene, const RuntimeRegistry* registry, int entity) {
    SceneEntity* e = scene.Find(entity);
    if (!e) return 0;
    const std::string type = reflect::TypeOf<Motion>().name;
    std::vector<TweenRequest> asks;
    for (size_t n = 0, count = e->CountComponents(type); n < count; ++n) {
        const game_production::Component* c = e->FindComponent(type, n);
        if (!c || !c->Known()) continue;
        motionsSeen_.insert({entity, n});
        asks.push_back(RequestOf(*static_cast<const Motion*>(c->value.Get()), entity));
    }
    size_t started = 0;
    for (const TweenRequest& r : asks) {  // (始めると物理が部品を足すことがある: 部品を見終わってから)
        std::string why;
        if (Start(scene, registry, r, &why)) {
            ++started;
        } else {
            Tell(std::format("motion:{}:{}", entity, static_cast<int>(r.channel)), "動き (Tween): " + why);
        }
    }
    return started;
}

void TweenWorld::StartMotions(Scene& scene, const RuntimeRegistry* registry) {
    struct Ask {
        TweenRequest request;
        size_t nth;
    };
    std::vector<Ask> asks;
    game_production::ForEachComponent(scene, reflect::TypeOf<Motion>().name, [&](SceneEntity& e, game_production::Component& c) {
        const size_t nth = e.NthOf(c);
        if (!motionsSeen_.insert({e.data.id, nth}).second) return;  // もう決めた
        const Motion& m = *static_cast<const Motion*>(c.value.Get());
        if (m.playOnStart) asks.push_back({RequestOf(m, e.data.id), nth});
    });
    // 同じ物の同じつまみの部品が 2 つ: 後のものが勝つ (Start が前のものを替える)。1 回だけ知らせる。
    std::map<std::pair<int, int>, int> seen;
    for (const Ask& a : asks) {
        if (++seen[{a.request.entity, static_cast<int>(a.request.channel)}] == 2) {
            Tell(std::format("twice:{}:{}", a.request.entity, static_cast<int>(a.request.channel)),
                 std::format("動き (Tween): 「{}」に{}を動かす部品が 2 つ以上あります。後のものが動きます", NameOf(scene, a.request.entity),
                             ChannelLabel(a.request.channel)));
        }
    }
    for (const Ask& a : asks) {  // (始めると物理が部品を足すことがある: 部品を見終わってから)
        std::string why;
        if (!Start(scene, registry, a.request, &why)) {
            Tell(std::format("motion:{}:{}", a.request.entity, static_cast<int>(a.request.channel)), "動き (Tween): " + why);
        }
    }
}

void TweenWorld::Advance(Scene& scene, const RuntimeRegistry* registry, float dt, std::vector<game_production::SystemEvent>* events) {
    StartMotions(scene, registry);
    const auto movers = Movers(registry);
    const double step = std::isfinite(dt) && dt > 0 ? dt : 0;
    const game_production::LocalTimeReader local(scene);  // (ヒットストップ: 動かす物ごとの速さ)
    std::vector<size_t> done;
    for (size_t i = 0; i < tracks_.size(); ++i) {
        Track& t = tracks_[i];
        const int entity = t.request.entity;
        if (!scene.Find(entity)) {  // 物が消えた
            done.push_back(i);
            continue;
        }
        t.time += step * local(entity);
        const TweenSample s = SampleTween(t.request.timing, t.time);
        if (!s.started) continue;
        if (!t.begun) {
            // 待つ が終わった: ここで始めの値を読む (今から足す はここからの差)。
            if (!t.target->read(scene, entity, t.request.channel, t.from)) {
                Tell(std::format("gone:{}:{}", entity, static_cast<int>(t.request.channel)),
                     std::format("「{}」の{}を読めなくなったので、その Tween をやめます", NameOf(scene, entity), ChannelLabel(t.request.channel)));
                done.push_back(i);
                continue;
            }
            t.to = TweenGoal(t.from, t.request.value, t.request.mask, t.request.relative);
            t.begun = true;
            if (Moves(t.request.channel) && moving_.insert(entity).second) {
                for (const auto& m : movers) {
                    if (m.item->begin) m.item->begin(scene, entity);
                }
            }
        }
        if (!t.target->write(scene, entity, t.request.channel, TweenMix(t.from, t.to, s.amount))) {
            done.push_back(i);
            continue;
        }
        if (s.finished) {
            done.push_back(i);
            if (events) {
                events->push_back({entity, kTweenDoneEvent, t.request.id, ChannelName(t.request.channel), entity});
            }
            if (!toldFinish_) {
                toldFinish_ = true;
                log::Info("Tween: 「{}」の{}の Tween が終わりました (この Play で最初のもの)", NameOf(scene, entity), ChannelLabel(t.request.channel));
            }
        }
    }
    for (auto it = done.rbegin(); it != done.rend(); ++it) tracks_.erase(tracks_.begin() + static_cast<std::ptrdiff_t>(*it));
    // 位置・回転を動かすものが無くなった物: 動かす前に戻す (物理: 元の剛体の種類)。同じフレームに次が始まった物はそのまま。
    for (auto it = moving_.begin(); it != moving_.end();) {
        const int entity = *it;
        const bool still = std::any_of(tracks_.begin(), tracks_.end(), [&](const Track& t) { return t.request.entity == entity && t.begun && Moves(t.request.channel); });
        if (still) {
            ++it;
            continue;
        }
        if (scene.Find(entity)) {
            for (const auto& m : movers) {
                if (m.item->end) m.item->end(scene, entity);
            }
        }
        it = moving_.erase(it);
    }
}

TweenWorld& TweenWorldOf(Scene& scene) { return scene.PlayState<TweenWorld>("rm_engine.tween.world"); }

void RunTween(game_production::SystemContext& ctx) { TweenWorldOf(ctx.scene).Advance(ctx.scene, ctx.registry, ctx.dt, ctx.events); }

}  // namespace rm::tween
