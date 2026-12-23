#include "rm_engine/vehicles_x_audio/runtime/Register.h"

#include "base/Log.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"
#include "rm_engine/vehicles_x_audio/runtime/BicycleSound.h"
#include "rm_engine/vehicles_x_audio/runtime/EngineSound.h"

#include <algorithm>
#include <cmath>

namespace rm::vehicles_x_audio {

EngineVoice EngineVoiceOf(const vehicles::Vehicle& v, const EngineSound& s) {
    float t = 0;
    if (v.running) {
        if (v.kind == vehicles::VehicleKind::Airplane) {
            t = v.throttle;
        } else if (v.maxRpm > v.minRpm) {
            t = (v.rpm - v.minRpm) / (v.maxRpm - v.minRpm);
        }
    }
    t = std::isfinite(t) ? std::clamp(t, 0.f, 1.f) : 0.f;
    EngineVoice out;
    out.pitch = s.idlePitch + (s.topPitch - s.idlePitch) * t;
    out.volume = s.idleVolume + (s.topVolume - s.idleVolume) * t;
    if (s.silentWhenEmpty && v.driver == 0) out.volume = 0;
    return out;
}

BicycleVoice BicycleVoiceOf(const vehicles::Vehicle& v, const BicycleSound& s) {
    BicycleVoice out;
    if (!v.running) return out;
    const float speed = std::isfinite(v.speed) ? std::fabs(v.speed) : 0.f;
    const float t = std::clamp(speed / std::max(v.maxSpeed, 0.1f), 0.f, 1.f);
    const float pitch = s.slowPitch + (s.topPitch - s.slowPitch) * t;
    const float start = std::clamp(speed / 1.0f, 0.f, 1.f);  // (動き出しの 1 m/s までで 0 から上げる)
    out.chain = {pitch, (v.rpm > 0 ? s.pedalVolume : s.coastVolume) * start};
    out.tire = {pitch, s.tireVolume * t};
    return out;
}

namespace {

// 指した物の最初の「音源」に、ピッチと音量を書く。false: 指しているのに音源が無い。
bool Voice(game_production::Scene& scene, const EntityRef& who, const EngineVoice& voice, const std::string& sourceType) {
    if (who.id == 0) return true;
    game_production::SceneEntity* e = scene.Find(static_cast<int>(who.id));
    game_production::Component* ac = e ? e->FindComponent(sourceType) : nullptr;
    if (!ac || !ac->Known()) return false;
    auto& source = *static_cast<game_x_audio::AudioSource*>(ac->value.Get());
    source.pitch = std::clamp(voice.pitch, 0.05f, 8.f);
    source.volume = std::clamp(voice.volume, 0.f, 4.f);
    return true;
}

}  // namespace

void RunBicycleSounds(game_production::SystemContext& ctx) {
    const std::string vehicleType = reflect::TypeOf<vehicles::Vehicle>().name;
    const std::string soundType = reflect::TypeOf<BicycleSound>().name;
    const std::string sourceType = reflect::TypeOf<game_x_audio::AudioSource>().name;
    game_production::ForEachComponent(ctx.scene, soundType, [&](game_production::SceneEntity& e, game_production::Component& sc) {
        game_production::Component* vc = sc.Known() ? e.FindComponent(vehicleType) : nullptr;
        if (!vc || !vc->Known()) return;
        auto& sound = *static_cast<BicycleSound*>(sc.value.Get());
        const BicycleVoice voice = BicycleVoiceOf(*static_cast<const vehicles::Vehicle*>(vc->value.Get()), sound);
        const bool chainOk = Voice(ctx.scene, sound.chain, voice.chain, sourceType);
        const bool tireOk = Voice(ctx.scene, sound.tire, voice.tire, sourceType);
        const bool ok = chainOk && tireOk;
        if (!ok && !sound.toldNoSource) log::Warn("自転車の音: 「{}」のチェーンかタイヤの音に指した物に、部品「音源」がありません", e.data.name);
        sound.toldNoSource = sound.toldNoSource || !ok;
    });
}

void RunEngineSounds(game_production::SystemContext& ctx) {
    const std::string vehicleType = reflect::TypeOf<vehicles::Vehicle>().name;
    const std::string soundType = reflect::TypeOf<EngineSound>().name;
    const std::string sourceType = reflect::TypeOf<game_x_audio::AudioSource>().name;
    game_production::ForEachComponent(ctx.scene, soundType, [&](game_production::SceneEntity& e, game_production::Component& sc) {
        game_production::Component* vc = sc.Known() ? e.FindComponent(vehicleType) : nullptr;
        if (!vc || !vc->Known()) return;
        auto& sound = *static_cast<EngineSound*>(sc.value.Get());
        game_production::Component* ac = e.FindComponent(sourceType);
        if (!ac || !ac->Known()) {
            if (!sound.toldNoSource) log::Warn("エンジンの音: 「{}」に部品「音源」がありません。音 (エンジンのループ)・ループ・始めから鳴らすをオンにして付けると鳴ります", e.data.name);
            sound.toldNoSource = true;
            return;
        }
        const EngineVoice voice = EngineVoiceOf(*static_cast<const vehicles::Vehicle*>(vc->value.Get()), sound);
        auto& source = *static_cast<game_x_audio::AudioSource*>(ac->value.Get());
        source.pitch = std::clamp(voice.pitch, 0.05f, 8.f);
        source.volume = std::clamp(voice.volume, 0.f, 4.f);
    });
}

void RegisterRuntime(RuntimeRegistry& registry) {
    static const game_production::ComponentInfo kEngineSound{.type = &reflect::TypeOf<EngineSound>, .space = "3d", .folder = "乗り物"};
    registry.Contribute(game_production::kComponentPoint, kEngineSound);
    static const game_production::SystemInfo kSystem{"エンジンの音", game_production::SystemPhase::Frame, 10, &RunEngineSounds};
    registry.Contribute(game_production::kSystemPoint, kSystem);
    static const game_production::ComponentInfo kBicycleSound{.type = &reflect::TypeOf<BicycleSound>, .space = "3d", .folder = "乗り物"};
    registry.Contribute(game_production::kComponentPoint, kBicycleSound);
    static const game_production::SystemInfo kBicycleSystem{"自転車の音", game_production::SystemPhase::Frame, 10, &RunBicycleSounds};
    registry.Contribute(game_production::kSystemPoint, kBicycleSystem);
}

}  // namespace rm::vehicles_x_audio

RM_RUNTIME_ENTRY(rm_engine, vehicles_x_audio, rm::vehicles_x_audio::RegisterRuntime)
