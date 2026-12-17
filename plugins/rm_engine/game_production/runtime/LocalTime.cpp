#include "rm_engine/game_production/runtime/LocalTime.h"

#include "rm_engine/game_production/runtime/PlayServices.h"

#include <algorithm>
#include <cmath>

namespace rm::game_production {

namespace {

const std::string& Key() {
    static const std::string key = kLocalTimeKey;
    return key;
}

float CleanScale(float scale) { return std::isfinite(scale) ? std::clamp(scale, 0.f, 100.f) : 1.f; }

}  // namespace

void LocalTimes::SetScale(int entity, float scale) {
    if (entity <= 0) return;
    clocks_[entity].scale = CleanScale(scale);
    DropIfPlain(entity);
}

float LocalTimes::OwnScale(int entity) const {
    const auto it = clocks_.find(entity);
    return it != clocks_.end() ? it->second.scale : 1.f;
}

void LocalTimes::HitStop(int entity, float seconds, float tremor) {
    if (entity <= 0) return;
    if (!(seconds > 0) || !std::isfinite(seconds)) {  // (0 以下・数でない: やめる)
        const auto it = clocks_.find(entity);
        if (it == clocks_.end()) return;
        it->second.stop = it->second.stopTotal = it->second.tremor = it->second.clock = 0;
        DropIfPlain(entity);
        return;
    }
    seconds = std::min(seconds, kHitStopMaxSeconds);
    tremor = std::isfinite(tremor) ? std::clamp(tremor, 0.f, kHitStopMaxTremor) : 0.f;
    LocalClock& c = clocks_[entity];
    if (c.stop > 0) {
        // 止めている間: 長い方・強い方 (震えの形は続ける)。
        if (seconds > c.stop) {
            c.stop = seconds;
            c.stopTotal = std::max(c.stopTotal, seconds);
        }
        c.tremor = std::max(c.tremor, tremor);
        return;
    }
    c.stop = c.stopTotal = seconds;
    c.tremor = tremor;
    c.clock = 0;
}

float LocalTimes::StopLeft(int entity) const {
    const auto it = clocks_.find(entity);
    return it != clocks_.end() ? it->second.stop : 0.f;
}

float LocalTimes::ScaleOf(const Scene& scene, int entity) const {
    if (clocks_.empty()) return 1.f;
    float s = 1.f;
    size_t steps = 0;
    const size_t limit = scene.Entities().size() + 1;  // (親の輪があっても止まる)
    for (const SceneEntity* e = scene.Find(entity); e && steps++ <= limit; e = e->data.parent > 0 ? scene.Find(e->data.parent) : nullptr) {
        const auto it = clocks_.find(e->data.id);
        if (it == clocks_.end()) continue;
        if (it->second.stop > 0) return 0.f;
        s *= it->second.scale;
    }
    return s;
}

void LocalTimes::Advance(const Scene& scene, float dt) {
    shake_.reset();
    if (clocks_.empty()) return;
    const float step = std::isfinite(dt) && dt > 0 ? dt : 0.f;
    for (auto it = clocks_.begin(); it != clocks_.end();) {
        LocalClock& c = it->second;
        if (c.stop > 0) {
            c.stop = std::max(0.f, c.stop - step);
            c.clock += step;
            if (c.stop <= 1e-6f) c.stop = c.stopTotal = c.tremor = c.clock = 0;
        }
        const bool plain = c.stop <= 0 && c.scale == 1.f;
        if (plain || !scene.Find(it->first)) {
            it = clocks_.erase(it);
        } else {
            ++it;
        }
    }
}

void LocalTimes::Clear() {
    clocks_.clear();
    shake_.reset();
    nudged_.clear();
}

void LocalTimes::AskCameraShake(float strength, float seconds) {
    if (!(strength > 0) || !(seconds > 0) || !std::isfinite(strength) || !std::isfinite(seconds)) return;
    if (shake_ && shake_->strength >= strength) return;  // (同じフレームの頼み: 強い方)
    shake_ = CameraShakeAsk{strength, seconds};
}

std::vector<std::pair<int, Vec3>> LocalTimes::Tremors() const {
    std::vector<std::pair<int, Vec3>> out;
    for (const auto& [id, c] : clocks_) {
        if (c.stop > 0 && c.tremor > 0 && c.stopTotal > 0) out.emplace_back(id, TremorOffset(c.tremor, c.stop / c.stopTotal, c.clock, id));
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });  // (いつも同じ順)
    return out;
}

void LocalTimes::DropIfPlain(int entity) {
    const auto it = clocks_.find(entity);
    if (it != clocks_.end() && it->second.stop <= 0 && it->second.scale == 1.f) clocks_.erase(it);
}

Vec3 TremorOffset(float tremor, float left, float clock, int entity) {
    if (!(tremor > 0) || !(left > 0)) return {0, 0, 0};
    constexpr float kTau = 6.2831853f;
    const float amount = tremor * std::clamp(left, 0.f, 1.f);
    const float phase = static_cast<float>(entity % 7) * 0.37f;  // (並んだ物がそろって揺れない)
    const float x = std::sin(kTau * (kTremorHz * clock) + phase);
    const float z = std::sin(kTau * (kTremorHz * 0.73f * clock) + 2.1f * phase) * 0.5f;
    return {amount * x, 0, amount * z};
}

const LocalTimes* FindLocalTimes(const Scene& scene) { return scene.FindPlayState<LocalTimes>(Key()); }
LocalTimes* FindLocalTimes(Scene& scene) { return scene.FindPlayState<LocalTimes>(Key()); }
LocalTimes& LocalTimesOf(Scene& scene) { return scene.PlayState<LocalTimes>(Key()); }

namespace {

const PlaceInfo* PlaceFor(const Scene& scene, const RuntimeRegistry& registry, int entity, Vec3& out) {
    for (const auto& p : registry.Contributions<PlaceInfo>(kPlacePoint)) {
        if (p.item->localPosition && p.item->setLocalPosition && p.item->localPosition(scene, entity, out)) return p.item;
    }
    return nullptr;
}

}  // namespace

void SettleTremors(Scene& scene, const RuntimeRegistry* registry) {
    LocalTimes* t = FindLocalTimes(scene);
    if (!t || t->Nudged().empty()) return;
    const std::vector<std::pair<int, Vec3>> nudged = std::exchange(t->Nudged(), {});
    if (!registry) return;
    for (const auto& [id, position] : nudged) {
        Vec3 now;
        if (const PlaceInfo* p = PlaceFor(scene, *registry, id, now)) p->setLocalPosition(scene, id, position);
    }
}

void ApplyTremors(Scene& scene, const RuntimeRegistry* registry) {
    LocalTimes* t = FindLocalTimes(scene);
    if (!t || !registry) return;
    SettleTremors(scene, registry);  // (2 回呼ばれても重ねない)
    for (const auto& [id, offset] : t->Tremors()) {
        Vec3 at;
        const PlaceInfo* p = PlaceFor(scene, *registry, id, at);
        if (!p) continue;
        t->Nudged().emplace_back(id, at);
        p->setLocalPosition(scene, id, {at.x + offset.x, at.y + offset.y, at.z + offset.z});
    }
}

}  // namespace rm::game_production
