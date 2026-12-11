#include "rm_engine/game_x_audio/runtime/Register.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_x_audio/runtime/AudioService.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"
#include "rm_engine/game_x_audio/runtime/AudioZone.h"

namespace rm::game_x_audio {

namespace {

std::unique_ptr<game_production::PlayService> CreateService(const game_production::PlayHost& host) { return std::make_unique<AudioService>(host); }

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    // 音源: 3D のゲームでも 2D のゲームでも同じ (1 つのエンティティに複数付けてよい: 足音と声)。
    static const game_production::ComponentInfo kSource{.type = &reflect::TypeOf<AudioSource>, .multiple = true, .folder = "音"};
    registry.Contribute(game_production::kComponentPoint, kSource);
    // 音の環境 (段階 ②): 聞く人が中にいる間、ミキサーのスナップショットを掛ける範囲。
    static const game_production::ComponentInfo kZone{.type = &reflect::TypeOf<AudioZone>, .folder = "音"};
    registry.Contribute(game_production::kComponentPoint, kZone);
    // ゲームが動く間の音 (エディターの Play とゲーム)。
    static const game_production::PlayServiceInfo kService{kAudioServiceName, &CreateService, "音"};
    registry.Contribute(game_production::kPlayServicePoint, kService);
    // スクリプト: rm::Audio / rm::AudioSource (sdk/RMAudio.h)。
    registry.Contribute(game_production::kScriptApiPoint, ScriptAudioPart());
    registry.Contribute(game_production::kScriptApiPoint, ScriptAudioPart2());  // (ミキサー)
    registry.Contribute(game_production::kScriptApiPoint, ScriptAudioPart3());  // (スナップショット)
    registry.Contribute(game_production::kScriptApiPoint, ScriptAudioPart4());  // (立体音響)
}

}  // namespace rm::game_x_audio

RM_RUNTIME_ENTRY(rm_engine, game_x_audio, rm::game_x_audio::RegisterRuntime)
