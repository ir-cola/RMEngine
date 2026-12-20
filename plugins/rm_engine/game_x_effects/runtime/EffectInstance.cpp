#include "rm_engine/game_x_effects/runtime/EffectInstance.h"

#include "base/Log.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <span>

namespace rm::game_x_effects {

using effects::EffectItem;
using effects::ItemKind;

// --- EffectAssets ---

void EffectAssets::Tell(const std::string& text) {
    if (told_.insert(text).second) log::Warn("{}", text);
}

std::shared_ptr<const effects::Effect> EffectAssets::Effect(const AssetRef& ref, const Read& read, bool often) {
    if (ref.Empty()) return nullptr;
    Loaded<effects::Effect>& l = effects_[ref.guid];
    const double now = game_x_particles::NowSeconds();
    if (now - l.lookedAt < (often ? game_x_particles::kLookOften : game_x_particles::kLookSeldom)) return l.value;
    l.lookedAt = now;
    const auto bytes = read ? read(ref) : std::nullopt;
    if (!bytes) {
        if (!l.value) Tell(std::format("エフェクト ({}) が見つかりません", ref.guid));
        return l.value;
    }
    if (l.value && *bytes == l.bytes) return l.value;
    std::string err;
    auto effect = effects::ReadEffect(*bytes, &err);
    if (!effect) {
        Tell(std::format("エフェクト ({}) を読めません: {}", ref.guid, err));
        return l.value;
    }
    l.bytes = *bytes;
    l.value = std::make_shared<const effects::Effect>(std::move(*effect));
    return l.value;
}

std::shared_ptr<const particles::ParticleEffect> EffectAssets::Particle(const AssetRef& ref, const Read& read, bool often) {
    if (ref.Empty()) return nullptr;
    Loaded<particles::ParticleEffect>& l = particles_[ref.guid];
    const double now = game_x_particles::NowSeconds();
    if (now - l.lookedAt < (often ? game_x_particles::kLookOften : game_x_particles::kLookSeldom)) return l.value;
    l.lookedAt = now;
    const auto bytes = read ? read(ref) : std::nullopt;
    if (!bytes) {
        if (!l.value) Tell(std::format("エフェクトの材料のパーティクル ({}) が見つかりません", ref.guid));
        return l.value;
    }
    if (l.value && *bytes == l.bytes) return l.value;
    std::string err;
    auto effect = particles::ReadEffect(*bytes, &err);
    if (!effect) {
        Tell(std::format("エフェクトの材料のパーティクル ({}) を読めません: {}", ref.guid, err));
        return l.value;
    }
    l.bytes = *bytes;
    l.value = std::make_shared<const particles::ParticleEffect>(std::move(*effect));
    return l.value;
}

// --- EffectInstance ---

void EffectInstance::Set(std::shared_ptr<const effects::Effect> effect) {
    if (effect == effect_) return;
    // (タブで編集した: 材料の数が同じなら粒はそのまま。数が変わったら段がずれるので作り直す)
    const bool same = effect && effect_ && effect->items.size() == effect_->items.size();
    effect_ = std::move(effect);
    if (!same) runs_.clear();
    runs_.resize(effect_ ? effect_->items.size() : 0);
}

void EffectInstance::Reset() {
    runs_.clear();
    runs_.resize(effect_ ? effect_->items.size() : 0);
    shapes_.clear();
    shapeItems_.clear();
}

void EffectInstance::Advance(const InstanceFrame& f, const ParticleLookup& particleOf, const particles::ModuleLookup& modules) {
    shapes_.clear();
    shapeItems_.clear();
    if (!effect_) return;
    const bool gpu = f.device && f.ctx && particles::CanRunParticles(f.device);
    for (size_t i = 0; i < effect_->items.size() && i < runs_.size(); ++i) {
        const EffectItem& item = effect_->items[i];
        Run& r = runs_[i];
        const bool active = f.on && item.enabled && effects::ItemActive(item, f.time);
        if (active && (!r.active || r.round != f.round)) {
            // 帯に入った (くり返し・始めからも): 新しく始める。前の粒は消えるまで残す。
            if (r.player) {
                r.player->SetEmitting(false);
                r.fading.push_back(std::move(r.player));
            }
            r.start = f.world;
            r.placed = true;
        }
        r.active = active;
        r.round = f.round;
        const space3d::Mat4 base = item.follow || !r.placed ? f.world : r.start;
        if (item.kind != ItemKind::Particle) {
            if (active) {
                if (auto s = effects::SampleShape(item, f.time, base)) {
                    shapes_.push_back(*s);
                    shapeItems_.push_back(i);
                }
            }
            continue;
        }
        if (!gpu) continue;
        const space3d::Mat4 world = base * effects::ItemOffset(item);
        const float dt = f.dt * std::max(item.particleSpeed, 0.f);
        std::shared_ptr<const particles::ParticleEffect> particle = particleOf ? particleOf(item.particle) : nullptr;
        if (active && !r.player && particle) r.player = std::make_unique<particles::EffectPlayer>();
        if (r.player) {
            if (particle) r.player->Set(particle, modules);
            r.player->SetEmitting(active);
            if (r.player->Effect()) r.player->Advance(f.device, f.ctx, &world.m[0][0], dt, f.collide);
            for (std::string& p : r.player->TakeProblems()) problems_.push_back(std::move(p));
            if (!active && (!r.player->Effect() || r.player->Finished())) r.player.reset();
        }
        for (auto& old : r.fading) {
            if (old->Effect()) old->Advance(f.device, f.ctx, &world.m[0][0], dt, f.collide);
        }
        std::erase_if(r.fading, [](const auto& p) { return !p->Effect() || p->Finished(); });
    }
}

void EffectInstance::Draw(ID3D11DeviceContext* ctx, const particles::ViewConstants& view, const particles::EffectPlayer::ImageLookup& images) {
    if (!effect_ || !ctx) return;
    effects::ShapeView sv{};
    std::copy(std::begin(view.viewProj), std::end(view.viewProj), sv.viewProj);
    sv.right = {view.right[0], view.right[1], view.right[2]};
    sv.up = {view.up[0], view.up[1], view.up[2]};
    // 段の順 (上から) に描く。続いた板・輪はまとめて 1 度に。
    size_t next = 0;  // shapes_ のまだ描いていない所
    auto flushTo = [&](size_t item) {
        size_t end = next;
        while (end < shapes_.size() && shapeItems_[end] < item) ++end;
        if (end > next) renderer_.Draw(ctx, std::span(shapes_).subspan(next, end - next), sv, images);
        next = end;
    };
    for (size_t i = 0; i < runs_.size(); ++i) {
        Run& r = runs_[i];
        if (!r.player && r.fading.empty()) continue;
        flushTo(i);
        for (auto& old : r.fading) old->Draw(ctx, view, images);
        if (r.player) r.player->Draw(ctx, view, images);
    }
    flushTo(runs_.size());
    for (std::string& p : renderer_.TakeProblems()) problems_.push_back(std::move(p));
}

bool EffectInstance::ParticlesGone() const {
    for (const Run& r : runs_) {
        if (r.player || !r.fading.empty()) return false;
    }
    return true;
}

std::vector<std::string> EffectInstance::TakeProblems() { return std::exchange(problems_, {}); }

uint64_t EffectInstance::Particles() const {
    uint64_t n = 0;
    for (const Run& r : runs_) {
        if (r.player) n += r.player->Count().alive;
        for (const auto& old : r.fading) n += old->Count().alive;
    }
    return n;
}

}  // namespace rm::game_x_effects
