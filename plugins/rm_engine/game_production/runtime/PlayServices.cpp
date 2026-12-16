#include "rm_engine/game_production/runtime/PlayServices.h"

#include "base/Profiler.h"

namespace rm::game_production {

void PlayServices::Start(PlayHost host) {
    Stop();
    host_ = std::make_unique<PlayHost>(std::move(host));
    if (!host_->registry) return;
    for (const auto& c : host_->registry->Contributions<PlayServiceInfo>(kPlayServicePoint)) {
        if (!c.item->create) continue;
        if (auto s = c.item->create(*host_)) {
            list_.emplace_back(c.item->name ? c.item->name : "", std::move(s));
            labels_.push_back(c.item->label && *c.item->label ? c.item->label : c.item->name ? c.item->name : "");
        }
    }
}

void PlayServices::Frame(const PlayFrame& f) {
    PlayFrame mine = f;
    mine.services = this;
    if (list_.empty()) return;
    RM_PROFILE("サービス (音 ・ ゲーム UI)", profile::Category::Systems);
    for (size_t i = 0; i < list_.size(); ++i) {
        const profile::Scope one(i < labels_.size() ? labels_[i] : "", profile::Category::Inherit);
        list_[i].second->Frame(mine);
    }
}

SoundPlayer* PlayServices::Sounds() const {
    for (const auto& [name, s] : list_) {
        if (auto* p = dynamic_cast<SoundPlayer*>(s.get())) return p;
    }
    return nullptr;
}

void PlayServices::SetPaused(bool paused) {
    for (auto& [name, s] : list_) s->SetPaused(paused);
}

void PlayServices::SceneSwitched(std::span<const int> kept) {
    for (auto& [name, s] : list_) s->SceneSwitched(kept);
}

PrepareCount PlayServices::Prepare(const Scene& scene, double until) {
    PrepareCount all;
    for (auto& [name, s] : list_) all += s->Prepare(scene, until);
    return all;
}

void PlayServices::Stop() {
    while (!list_.empty()) list_.pop_back();
    labels_.clear();
    host_.reset();
}

PlayService* PlayServices::Find(std::string_view name) const {
    for (const auto& [n, s] : list_) {
        if (n == name) return s.get();
    }
    return nullptr;
}

bool EntityPose(const RuntimeRegistry& registry, const Scene& scene, int entity, Pose& out) {
    for (const auto& c : registry.Contributions<PlaceInfo>(kPlacePoint)) {
        if (c.item->pose && c.item->pose(scene, entity, out)) return true;
    }
    return false;
}

bool ReadGhostPose(const RuntimeRegistry& registry, const Scene& scene, int entity, GhostPose& out) {
    for (const auto& c : registry.Contributions<PlaceInfo>(kPlacePoint)) {
        if (c.item->ghostRead && c.item->ghostRead(scene, entity, out)) return true;
    }
    return false;
}

bool WriteGhostPose(const RuntimeRegistry& registry, Scene& scene, int entity, const GhostPose& pose) {
    for (const auto& c : registry.Contributions<PlaceInfo>(kPlacePoint)) {
        if (c.item->ghostWrite && c.item->ghostWrite(scene, entity, pose)) return true;
    }
    return false;
}

}  // namespace rm::game_production
