#include "rm_engine/vehicles_x_audio/runtime/Register.h"

#include "base/Log.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"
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
}

}  // namespace rm::vehicles_x_audio

RM_RUNTIME_ENTRY(rm_engine, vehicles_x_audio, rm::vehicles_x_audio::RegisterRuntime)
