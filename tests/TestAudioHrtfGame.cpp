// ゲーム制作 × 音 の段階 ③ 立体音響 (docs/AUDIO_MIXER.md 9 章) のテスト: AudioService がゲームの設定の「立体音響」を
// エンジンへ渡す (Play の始め・変わったとき)、スクリプトの SetHrtf がそれより強く ■ で戻る、音源の「立体音響」が
// PlayParams::hrtf になる (距離で小さくするときだけ。変えても鳴らし直さない)、スクリプトの版 4。無音のエンジン: 出す先は
// 2 チャンネル・ヘッドホンでない (いつも → 掛ける、自動 → 掛けない)。どの声に掛けるか・声の計算はエンジンのテスト
// (TestAudioHrtf と AudioEngine のもの)。

#include "Test.h"

#include <chrono>
#include <thread>

#include "core/RuntimeRegistry.h"
#include "rm_engine/audio/runtime/Sound.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_x_3d/runtime/Id.h"
#include "rm_engine/game_x_audio/runtime/AudioService.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"
#include "rm_engine/game_x_audio/runtime/Id.h"
#include "rm_engine/game_x_audio/runtime/sdk/RMAudioAbi.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <string>
#include <unordered_map>
#include <vector>

using namespace rm;
using namespace rm::game_production;
using namespace rm::game_x_audio;

namespace {

constexpr char kBeep[] = "0123456789abcdef0123456789abcf01";

// 1 回の Play (無音): 3D のコネクター (エンティティの居場所) と 音 のランタイムの部品。Start でもう一度始められる (■ → ▶)。
struct Play {
    RuntimeRegistry registry;
    GameSettings settings;
    Scene scene;
    PlayServices services;
    std::unordered_map<std::string, std::string> files;

    explicit Play(HrtfSetting use = HrtfSetting::Auto, int voices = 32) {
        const PluginId ids[] = {game_x_3d::kPluginId.Id(), game_x_audio::kPluginId.Id()};
        RegisterRuntimeParts(registry, ids);
        const reflect::TypeDesc* tf = &reflect::TypeOf<space3d::Transform>();
        const reflect::TypeDesc* src = &reflect::TypeOf<AudioSource>();
        scene.SetComponentTypes({tf, src}, {src});
        files[kBeep] = audio::WriteWav16(std::vector<float>(800, 0.1f), {8000, 1});
        settings.spatialSound.use = use;
        settings.spatialSound.voices = voices;
        Start();
    }
    void Start() {
        PlayHost host;
        host.registry = &registry;
        host.settings = &settings;
        host.asset = [this](const AssetRef& r) -> std::optional<std::string> {
            const auto it = files.find(r.guid);
            return it == files.end() ? std::nullopt : std::optional<std::string>(it->second);
        };
        host.silent = true;
        services.Start(std::move(host));
    }
    AudioService& Audio() { return *static_cast<AudioService*>(services.Find(kAudioServiceName)); }
    audio::AudioEngine::HrtfStatus Hrtf() { return Audio().Engine().Hrtf(); }
    void Frame(float dt = 0.02f) { services.Frame({scene, 0, dt}); }
    int Entity3D(Vec3 at) {
        const int e = scene.Create("物");
        scene.AddComponent(e, reflect::TypeOf<space3d::Transform>());
        static_cast<space3d::Transform*>(scene.Find(e)->FindComponent(reflect::TypeOf<space3d::Transform>().name)->value.Get())->position = at;
        return e;
    }
    AudioSource& Source(int e) {
        scene.AddComponent(e, reflect::TypeOf<AudioSource>());
        auto& a = *static_cast<AudioSource*>(scene.Find(e)->FindComponent(reflect::TypeOf<AudioSource>().name)->value.Get());
        a.sound.guid = kBeep;
        a.loop = true;
        a.spatial = true;
        return a;
    }
};

}  // namespace

RM_TEST(AudioHrtfGame_SettingModes) {
    CHECK(HrtfModeOf(HrtfSetting::Auto) == audio::HrtfMode::Auto);
    CHECK(HrtfModeOf(HrtfSetting::On) == audio::HrtfMode::On);
    CHECK(HrtfModeOf(HrtfSetting::Off) == audio::HrtfMode::Off);
}

RM_TEST(AudioHrtfGame_SettingsReachTheEngine) {
    // Play の始め: ゲームの設定のもの。
    Play p(HrtfSetting::Off, 8);
    AudioService& a = p.Audio();
    CHECK(p.Hrtf().mode == audio::HrtfMode::Off && p.Hrtf().maxVoices == 8);
    CHECK(a.HrtfSetting() == audio::HrtfMode::Off && !a.HrtfActive());
    // Play 中にゲームの設定を変えた: 次のフレームでエンジンへ。無音のエンジンは 2 チャンネル: いつも → 掛ける。
    p.settings.spatialSound.use = HrtfSetting::On;
    p.settings.spatialSound.voices = 16;
    p.Frame();
    CHECK(p.Hrtf().mode == audio::HrtfMode::On && p.Hrtf().maxVoices == 16);
    CHECK(a.HrtfSetting() == audio::HrtfMode::On && a.HrtfActive() && p.Hrtf().outChannels == 2);
    // 自動: ヘッドホンでない (無音のエンジン) ので掛けない。
    p.settings.spatialSound.use = HrtfSetting::Auto;
    p.Frame();
    CHECK(p.Hrtf().mode == audio::HrtfMode::Auto && !p.Hrtf().headphones);
    CHECK(a.HrtfSetting() == audio::HrtfMode::Auto && !a.HrtfActive());
}

RM_TEST(AudioHrtfGame_ScriptOverridesUntilStop) {
    Play p(HrtfSetting::Off, 8);
    // スクリプト (遊ぶ人の設定画面): すぐエンジンへ。ゲームの設定より強い。
    p.Audio().SetHrtf(audio::HrtfMode::On);
    CHECK(p.Hrtf().mode == audio::HrtfMode::On && p.Audio().HrtfSetting() == audio::HrtfMode::On && p.Audio().HrtfActive());
    p.settings.spatialSound.use = HrtfSetting::Auto;
    p.settings.spatialSound.voices = 4;
    p.Frame();
    CHECK(p.Hrtf().mode == audio::HrtfMode::On && p.Hrtf().maxVoices == 4);  // (数はゲームの設定のまま追う)
    p.Audio().SetHrtf(audio::HrtfMode::Off);
    p.Frame();
    CHECK(p.Hrtf().mode == audio::HrtfMode::Off && !p.Audio().HrtfActive());
    // ■ → ▶: スクリプトの物は消え、ゲームの設定から。
    p.services.Stop();
    p.settings.spatialSound.use = HrtfSetting::On;
    p.Start();
    CHECK(p.Audio().HrtfSetting() == audio::HrtfMode::On && p.Hrtf().mode == audio::HrtfMode::On && p.Hrtf().maxVoices == 4);
}

RM_TEST(AudioHrtfGame_SourceHrtf) {
    // 立体音響は距離で小さくするときだけ (既定 オン)。
    AudioSource src;
    CHECK(src.hrtf && !src.spatial && !DistanceParams(src).hrtf);
    src.spatial = true;
    CHECK(DistanceParams(src).hrtf);
    src.hrtf = false;
    CHECK(!DistanceParams(src).hrtf);
    // Play 中に「立体音響」を変えても同じ声 (距離の設定と同じく SetDistanceModel で渡す。鳴らし直さない)。
    // (エンジンに届いた PlayParams::hrtf そのものは、ここからは見えない: SpatialOf().hrtf はエンジンが選んだ結果)
    Play p(HrtfSetting::On);
    const int e = p.Entity3D({0, 0, 3});
    AudioSource& s = p.Source(e);
    p.Frame();
    const auto voice = p.Audio().SourceVoice(p.scene, e);
    CHECK(voice != 0);
    s.hrtf = false;
    p.Frame();
    s.hrtf = true;
    p.Frame();
    CHECK(p.Audio().SourceVoice(p.scene, e) == voice);
}

RM_TEST(AudioHrtfGame_SourceHrtfReachesTheEngine) {
    // つなぎ全体: 音源の「立体音響」→ PlayParams::hrtf → エンジンが選ぶ (いつも・無音の 2 チャンネル)。外すと左右に振るだけ。
    Play p(HrtfSetting::On);
    const int e = p.Entity3D({2, 0, 3});
    AudioSource& s = p.Source(e);
    const auto waitFor = [&](float want) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < until) {
            p.Frame();
            const auto voice = p.Audio().SourceVoice(p.scene, e);
            if (voice != 0 && p.Audio().Engine().SpatialOf(voice).hrtf == want) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return false;
    };
    CHECK(waitFor(1.f));
    CHECK(p.Hrtf().voices == 1);
    const auto voice = p.Audio().SourceVoice(p.scene, e);
    CHECK(p.Audio().Engine().SpatialOf(voice).direction.azimuth > 0);  // (右前)
    s.hrtf = false;
    CHECK(waitFor(0.f));
    CHECK(p.Hrtf().voices == 0);
}

RM_TEST(AudioHrtfGame_ScriptPart4) {
    Play p(HrtfSetting::Off);
    ScriptWorld w;
    w.scene = &p.scene;
    w.services = &p.services;
    const auto& part = ScriptAudioPart4();
    CHECK(std::string_view(part.name) == RM_PART_AUDIO && part.version == RM_PART_AUDIO_VERSION4);
    const auto* api = static_cast<const RmAudioApi4*>(part.table);
    // 版 1・版 2・版 3 と同じ並び。
    CHECK(api->v3.v2.v1.play == static_cast<const RmAudioApi*>(ScriptAudioPart().table)->play);
    CHECK(api->v3.v2.setBusVolume == static_cast<const RmAudioApi2*>(ScriptAudioPart2().table)->setBusVolume);
    CHECK(api->v3.setSnapshot == static_cast<const RmAudioApi3*>(ScriptAudioPart3().table)->setSnapshot);
    // 版 4 も Register が口に出す (古い版も残る: 前にビルドしたスクリプトはそのまま)。
    bool found4 = false, found3 = false;
    for (const auto& c : p.registry.Contributions<ScriptApiPart>(kScriptApiPoint)) {
        if (std::string_view(c.item->name) != RM_PART_AUDIO) continue;
        found4 = found4 || c.item->version == RM_PART_AUDIO_VERSION4;
        found3 = found3 || c.item->version == RM_PART_AUDIO_VERSION3;
    }
    CHECK(found4 && found3);
    // 0 = 自動、1 = いつも、2 = 使わない。
    CHECK(api->hrtfSetting(&w) == 2 && api->hrtfActive(&w) == 0);
    CHECK(api->setHrtf(&w, 1) == 1 && api->hrtfSetting(&w) == 1 && api->hrtfActive(&w) == 1);
    CHECK(api->setHrtf(&w, 0) == 1 && api->hrtfSetting(&w) == 0 && api->hrtfActive(&w) == 0);
    CHECK(p.Hrtf().mode == audio::HrtfMode::Auto);
    // 範囲の外: 何もしない。
    CHECK(api->setHrtf(&w, 3) == 0 && api->setHrtf(&w, -1) == 0 && api->hrtfSetting(&w) == 0);
    // サービスがない: 何もしない。
    ScriptWorld none;
    CHECK(api->setHrtf(&none, 1) == 0 && api->hrtfSetting(&none) == 0 && api->hrtfActive(&none) == 0);
}
