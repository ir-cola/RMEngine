#include "rm_engine/game_x_audio/runtime/AudioService.h"

#include "core/reflect/Data.h"
#include "rm_engine/audio/runtime/Sound.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_audio/runtime/SoundPack.h"
#include "rm_engine/game_x_audio/runtime/sdk/RMAudioAbi.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <limits>
#include <unordered_set>

namespace rm::game_x_audio {

AudioService::Facts AudioService::DebugFacts() const {
    Facts f;
    f.device = engine_ && engine_->HasDevice();
    f.voices = engine_ ? engine_->Voices() : 0;
    f.sources = sources_.size();
    if (music_ != 0 && engine_ && engine_->IsPlaying(music_)) {
        const AssetRef ref{musicSound_};
        f.music = host_.name ? host_.name(ref) : std::string();
        if (f.music.empty()) f.music = musicSound_;
    }
    f.master = Volume(BusVolume::Master);
    f.musicVolume = Volume(BusVolume::Music);
    f.effects = Volume(BusVolume::Effects);
    return f;
}

namespace gp = game_production;

namespace {

// 鳴っている声には後から変えられない値が変わった (変わったら鳴らし直す)。距離は 距離で小さくする のときだけ。
bool NeedsRestart(const AudioSource& was, const AudioSource& now) {
    return was.sound != now.sound || was.loop != now.loop || was.bus != now.bus || was.spatial != now.spatial ||
           (now.spatial && (was.minDistance != now.minDistance || was.maxDistance != now.maxDistance));
}

}  // namespace

// (音を出す装置はエンジンのスレッドが開く。無かったときの知らせは、エンジンの知らせとして Frame で届く)
AudioService::AudioService(const gp::PlayHost& host) : host_(host), engine_(std::make_unique<audio::AudioEngine>(host.silent)) {}

AudioService::~AudioService() { engine_.reset(); }  // (すべての声が止まり、デバイスが閉じる)

void AudioService::Tell(int level, const std::string& text) {
    if (host_.log) host_.log(level, text);
}

const audio::SoundSource* AudioService::Sound(const AssetRef& ref) {
    if (ref.Empty()) return nullptr;
    if (const auto it = sounds_.find(ref.guid); it != sounds_.end()) return it->second ? &*it->second : nullptr;
    std::optional<audio::SoundSource> made;
    std::string name = host_.name ? host_.name(ref) : std::string();
    if (name.empty()) name = ref.guid;
    if (auto bytes = host_.asset ? host_.asset(ref) : std::nullopt) {
        audio::SoundSource s;
        json::Value import;
        if (const auto pack = UnpackSound(*bytes)) {  // ゲームのもの: 取り込みの設定つきでベイク済み
            if (!pack->name.empty()) name = pack->name;
            import = pack->import;
            s.bytes = std::make_shared<const std::string>(pack->file);
        } else {
            import = host_.import ? host_.import(ref) : json::Value::MakeObject();
            s.bytes = std::make_shared<const std::string>(std::move(*bytes));
        }
        asset::SoundImport settings;
        reflect::Load(settings, import);
        audio::ApplyImport(s, settings);
        s.key = ref.guid;
        s.name = name;
        made = std::move(s);
        Tell(0, std::format("音: 「{}」を鳴らします", name));
    } else {
        Tell(1, std::format("音: 「{}」がありません (アセットが消えたか、書き出しに入っていません)", name));
    }
    const auto& slot = sounds_.emplace(ref.guid, std::move(made)).first->second;
    return slot ? &*slot : nullptr;
}

void AudioService::Frame(const gp::PlayFrame& f) {
    // 音量: ゲーム設定のもの (Play 中に編集すると、すぐ聞こえる)、またはスクリプトのもの。
    engine_->SetVolumes(Volume(BusVolume::Master), Volume(BusVolume::Music), Volume(BusVolume::Effects));
    // 聞く人: ゲームのカメラ。
    gp::Pose ear;
    if (f.camera != 0 && f.camera <= static_cast<uint64_t>(std::numeric_limits<int>::max()) && host_.registry &&
        gp::EntityPose(*host_.registry, f.scene, static_cast<int>(f.camera), ear)) {
        engine_->SetListener(ear.position, ear.forward, ear.up);
    }
    // 動いているエンティティの 音源 部品: 新しいものは鳴り始め、他は値に追従する。
    std::unordered_map<SourceKey, Source, KeyHash> seen;
    seen.reserve(sources_.size());
    gp::ForEachComponent(f.scene, reflect::TypeOf<AudioSource>().name, [&](gp::SceneEntity& e, gp::Component& c) {
        if (!c.Known()) return;
        const auto* a = static_cast<const AudioSource*>(c.value.Get());
        const SourceKey key{a, e.data.id};
        auto old = sources_.find(key);
        Source s;
        bool fresh = old == sources_.end();
        if (!fresh) {
            s = old->second;
            sources_.erase(old);
        }
        s.entity = e.data.id;
        s.settled = true;
        if (fresh) {
            if (a->playOnStart) StartSource(*a, s, f.scene);
        } else if (s.voice != 0) {
            if (!engine_->IsPlaying(s.voice)) {
                s.voice = 0;  // 終わった
            } else if (NeedsRestart(s.started, *a)) {
                // 音・ループ・鳴らす先・距離が変わった: 鳴っている声には後から変えられないので、新しい値で
                // 鳴らし直す (スクリプトが一時停止していたものは、一時停止のまま)。
                const bool paused = s.paused;
                StartSource(*a, s, f.scene);
                if (paused && s.voice != 0) {
                    engine_->SetPaused(s.voice, true);
                    s.paused = true;
                }
            } else {
                engine_->SetVolume(s.voice, a->volume);
                engine_->SetPitch(s.voice, a->pitch);
                gp::Pose at;
                if (a->spatial && host_.registry && gp::EntityPose(*host_.registry, f.scene, e.data.id, at)) engine_->SetPosition(s.voice, at.position);
            }
        }
        seen.emplace(key, s);
    });
    // なくなったもの (削除、オフ): フェード付きで止める。
    for (auto& [key, s] : sources_) StopVoice(s);
    sources_ = std::move(seen);
    // 前のシーンの音楽のうち、このシーンの 音源 が引き継がなかったもの。
    if (musicOrphan_) {
        if (music_ != 0) engine_->Stop(music_, musicFade_);
        music_ = 0;
        musicSound_.clear();
        musicOwner_ = nullptr;
        musicOrphan_ = false;
    }
    if (music_ != 0 && !engine_->IsPlaying(music_)) music_ = 0;
    engine_->Update(f.dt);
    for (const std::string& m : engine_->TakeMessages()) Tell(1, "音: " + m);
}

void AudioService::SetPaused(bool paused) { engine_->PauseAll(paused); }

void AudioService::SceneSwitched(std::span<const int> kept) {
    const std::unordered_set<int> stay(kept.begin(), kept.end());
    std::unordered_map<SourceKey, Source, KeyHash> carried;  // (残す物の音源: 部品のオブジェクトも id も同じなので続く)
    for (auto& [key, s] : sources_) {
        if (stay.contains(s.entity)) {
            carried.emplace(key, s);
            continue;
        }
        if (s.voice != 0 && s.voice == music_) {
            musicOrphan_ = true;  // (次の Frame: 同じ BGM が引き継ぐか、止める)
            musicFade_ = s.fade;
            musicOwner_ = nullptr;
            continue;
        }
        StopVoice(s);
    }
    sources_ = std::move(carried);
}

game_production::PrepareCount AudioService::Prepare(const game_production::Scene& scene, double until) {
    game_production::PrepareCount n;
    const std::string type = reflect::TypeOf<AudioSource>().name;
    for (const gp::SceneEntity& e : scene.Entities()) {
        for (const gp::Component& c : e.components) {
            if (c.type != type || !c.Known()) continue;
            const AudioSource* a = static_cast<const AudioSource*>(c.value.Get());
            if (a->sound.Empty()) continue;
            ++n.total;
            if (sounds_.contains(a->sound.guid) || game_production::LoadClock() < until) {
                Sound(a->sound);  // (開いてある物はそのまま)
                ++n.done;
            }
        }
    }
    return n;
}

AudioService::VoiceId AudioService::StartSource(const AudioSource& c, Source& s, gp::Scene& scene) {
    if (s.voice != 0) {
        const float fade = s.fade;
        s.fade = 0;  // (また鳴らす: 前のものはすぐ止める)
        StopVoice(s);
        s.fade = fade;
    }
    s.paused = false;
    s.fade = c.fade;
    s.started = c;
    audio::PlayParams p;
    p.volume = c.volume;
    p.pitch = c.pitch;
    p.loop = c.loop;
    p.fadeIn = c.fade;
    gp::Pose at;
    if (c.spatial && host_.registry && gp::EntityPose(*host_.registry, scene, s.entity, at)) {
        p.spatial = true;
        p.position = at.position;
        p.minDistance = c.minDistance;
        p.maxDistance = c.maxDistance;
    }
    if (c.bus == AudioBus::Music) {
        s.voice = StartMusic(c.sound, p, c.fade, &c);
    } else {
        const audio::SoundSource* sound = Sound(c.sound);
        s.voice = sound ? engine_->Play(*sound, p) : 0;
    }
    return s.voice;
}

AudioService::VoiceId AudioService::StartMusic(const AssetRef& ref, audio::PlayParams params, double fade, const void* owner) {
    // 同じ音がもう音楽として鳴っている: そのまま続ける (同じ BGM のシーンに切り替えたとき)。
    if (music_ != 0 && !ref.Empty() && musicSound_ == ref.guid && engine_->IsPlaying(music_)) {
        musicOwner_ = owner;
        musicOrphan_ = false;
        musicFade_ = static_cast<float>(fade);
        engine_->SetVolume(music_, params.volume);
        return music_;
    }
    if (music_ != 0) engine_->Stop(music_, fade);  // 新しいものがフェードインする間に、フェードアウトする
    music_ = 0;
    musicSound_.clear();
    musicOwner_ = nullptr;
    musicOrphan_ = false;
    const audio::SoundSource* sound = Sound(ref);
    if (!sound) return 0;
    params.bus = audio::Bus::Music;
    params.fadeIn = fade;
    music_ = engine_->Play(*sound, params);
    musicSound_ = ref.guid;
    musicOwner_ = owner;
    musicFade_ = static_cast<float>(fade);
    return music_;
}

void AudioService::StopVoice(Source& s) {
    if (s.voice == 0) return;
    engine_->Stop(s.voice, s.fade);
    if (s.voice == music_) {
        music_ = 0;
        musicSound_.clear();
        musicOwner_ = nullptr;
    }
    s.voice = 0;
}

AudioService::VoiceId AudioService::PlayOnce(const AssetRef& ref, float volume, float pitch, const Vec3* position) {
    const audio::SoundSource* sound = Sound(ref);
    if (!sound) return 0;
    audio::PlayParams p;
    p.volume = volume;
    p.pitch = pitch;
    if (position) {
        p.spatial = true;
        p.position = *position;
    }
    return engine_->Play(*sound, p);
}

void AudioService::Stop(VoiceId voice, float fade) {
    if (voice == 0) return;
    engine_->Stop(voice, fade);
    if (voice == music_) {
        music_ = 0;
        musicSound_.clear();
        musicOwner_ = nullptr;
    }
}

bool AudioService::Playing(VoiceId voice) const { return voice != 0 && engine_->IsPlaying(voice); }

void AudioService::PlayMusic(const AssetRef& ref, float volume, float fade) {
    audio::PlayParams p;
    p.volume = volume;
    p.loop = true;
    StartMusic(ref, p, std::max(0.f, fade), nullptr);
}

void AudioService::StopMusic(float fade) {
    if (music_ == 0) return;
    Stop(music_, std::max(0.f, fade));
}

void AudioService::SetVolume(BusVolume bus, float volume) {
    const auto i = static_cast<size_t>(bus);
    if (i < 3) scriptVolume_[i] = std::clamp(volume, 0.f, 2.f);
}

float AudioService::Volume(BusVolume bus) const {
    const auto i = static_cast<size_t>(bus);
    if (i >= 3) return 0;
    if (scriptVolume_[i] >= 0) return scriptVolume_[i];
    const gp::AudioVolumes v = host_.settings ? host_.settings->volume : gp::AudioVolumes{};
    return bus == BusVolume::Master ? v.master : bus == BusVolume::Music ? v.music : v.effects;
}

std::pair<AudioSource*, AudioService::Source*> AudioService::SourceOf(gp::Scene& scene, int entity) {
    gp::SceneEntity* e = scene.Find(entity);
    gp::Component* c = e ? e->FindComponent(reflect::TypeOf<AudioSource>().name) : nullptr;
    if (!c || !c->Known()) return {nullptr, nullptr};
    auto* a = static_cast<AudioSource*>(c->value.Get());
    Source& s = sources_[SourceKey{a, entity}];  // (新しいもの: スクリプトが始めたので 始めから鳴らす ではない)
    s.entity = entity;
    return {a, &s};
}

bool AudioService::SourcePlay(gp::Scene& scene, int entity) {
    const auto [a, s] = SourceOf(scene, entity);
    if (!a) return false;
    s->settled = true;
    StartSource(*a, *s, scene);
    return true;
}

bool AudioService::SourceStop(gp::Scene& scene, int entity) {
    const auto [a, s] = SourceOf(scene, entity);
    if (!a) return false;
    s->settled = true;
    StopVoice(*s);
    return true;
}

bool AudioService::SourcePause(gp::Scene& scene, int entity, bool paused) {
    const auto [a, s] = SourceOf(scene, entity);
    if (!a) return false;
    // まだ Frame が見ていない (BeginPlay から): ここで作った音源は次の Frame で「新しい」ものではないので、
    // 始めから鳴らす はここで始める (Pause(true) なら一時停止のまま始まり、Pause(false) で鳴る)。
    if (!s->settled) {
        s->settled = true;
        if (a->playOnStart) StartSource(*a, *s, scene);
    }
    if (s->voice != 0) engine_->SetPaused(s->voice, paused);
    s->paused = paused;
    return true;
}

bool AudioService::SourcePlaying(gp::Scene& scene, int entity) {
    // 頼まれただけ: 何も作らない (ここで作った音源は次の Frame では「新しい」ものではなくなり、
    // その 始めから鳴らす は始まらない - BeginPlay で頼むスクリプトが音を消していた)。
    gp::SceneEntity* e = scene.Find(entity);
    gp::Component* c = e ? e->FindComponent(reflect::TypeOf<AudioSource>().name) : nullptr;
    if (!c || !c->Known()) return false;
    const auto it = sources_.find(SourceKey{static_cast<AudioSource*>(c->value.Get()), entity});
    return it != sources_.end() && it->second.voice != 0 && engine_->IsPlaying(it->second.voice);
}

// --- スクリプトの部分 (RMAudioAbi.h): RmApi::ctx は ゲーム制作 の ScriptWorld --------------
namespace {

AudioService* ServiceOf(void* ctx) {
    auto& w = *static_cast<gp::ScriptWorld*>(ctx);
    return w.services ? static_cast<AudioService*>(w.services->Find(kAudioServiceName)) : nullptr;
}

AssetRef RefOf(const char* guid) {
    AssetRef r;
    if (guid) r.guid.assign(guid, strnlen(guid, RM_ASSET_ID_SIZE));
    return r;
}

int EntityId(uint64_t id) { return id == 0 || id > static_cast<uint64_t>(std::numeric_limits<int>::max()) ? 0 : static_cast<int>(id); }

uint64_t Play(void* ctx, const char* guid, float volume, float pitch, const float* position) {
    AudioService* s = ServiceOf(ctx);
    if (!s) return 0;
    const Vec3 p = position ? Vec3{position[0], position[1], position[2]} : Vec3{};
    return s->PlayOnce(RefOf(guid), volume, pitch, position ? &p : nullptr);
}
void StopV(void* ctx, uint64_t voice, float fade) {
    if (AudioService* s = ServiceOf(ctx)) s->Stop(voice, fade);
}
int PlayingV(void* ctx, uint64_t voice) {
    AudioService* s = ServiceOf(ctx);
    return s && s->Playing(voice) ? 1 : 0;
}
void PlayMusicV(void* ctx, const char* guid, float volume, float fade) {
    if (AudioService* s = ServiceOf(ctx)) s->PlayMusic(RefOf(guid), volume, fade);
}
void StopMusicV(void* ctx, float fade) {
    if (AudioService* s = ServiceOf(ctx)) s->StopMusic(fade);
}
void SetVolumeV(void* ctx, int bus, float volume) {
    if (AudioService* s = ServiceOf(ctx); s && bus >= 0 && bus <= 2) s->SetVolume(static_cast<AudioService::BusVolume>(bus), volume);
}
float VolumeV(void* ctx, int bus) {
    AudioService* s = ServiceOf(ctx);
    return s && bus >= 0 && bus <= 2 ? s->Volume(static_cast<AudioService::BusVolume>(bus)) : 0.f;
}
int SourceV(void* ctx, uint64_t entity, int op) {
    auto& w = *static_cast<gp::ScriptWorld*>(ctx);
    AudioService* s = ServiceOf(ctx);
    const int id = EntityId(entity);
    if (!s || !w.scene || id == 0) return 0;
    switch (op) {
        case 0: return s->SourcePlay(*w.scene, id) ? 1 : 0;
        case 1: return s->SourceStop(*w.scene, id) ? 1 : 0;
        case 2: return s->SourcePause(*w.scene, id, true) ? 1 : 0;
        case 3: return s->SourcePause(*w.scene, id, false) ? 1 : 0;
        default: return 0;
    }
}
int SourceSetV(void* ctx, uint64_t entity, int what, float value) {
    auto& w = *static_cast<gp::ScriptWorld*>(ctx);
    const int id = EntityId(entity);
    gp::SceneEntity* e = w.scene && id != 0 ? w.scene->Find(id) : nullptr;
    gp::Component* c = e ? e->FindComponent(reflect::TypeOf<AudioSource>().name) : nullptr;
    if (!c || !c->Known()) return 0;
    auto* a = static_cast<AudioSource*>(c->value.Get());  // (フレームの終わりに聞こえる: Frame が値に追従する)
    if (what == 0) a->volume = std::clamp(value, 0.f, 4.f);
    if (what == 1) a->pitch = audio::ClampPitch(value);
    return 1;
}
int SourcePlayingV(void* ctx, uint64_t entity) {
    auto& w = *static_cast<gp::ScriptWorld*>(ctx);
    AudioService* s = ServiceOf(ctx);
    const int id = EntityId(entity);
    return s && w.scene && id != 0 && s->SourcePlaying(*w.scene, id) ? 1 : 0;
}

constexpr RmAudioApi kTable{&Play, &StopV, &PlayingV, &PlayMusicV, &StopMusicV, &SetVolumeV, &VolumeV, &SourceV, &SourceSetV, &SourcePlayingV};

}  // namespace

const gp::ScriptApiPart& ScriptAudioPart() {
    static const gp::ScriptApiPart part{RM_PART_AUDIO, RM_PART_AUDIO_VERSION, &kTable};
    return part;
}

}  // namespace rm::game_x_audio
