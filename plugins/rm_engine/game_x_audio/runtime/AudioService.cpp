#include "rm_engine/game_x_audio/runtime/AudioService.h"

#include "core/reflect/Data.h"
#include "rm_engine/audio/runtime/Sound.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_audio/runtime/SoundPack.h"
#include "rm_engine/game_x_audio/runtime/sdk/RMAudioAbi.h"

#include <algorithm>
#include <cmath>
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
    return was.sound != now.sound || was.loop != now.loop || was.bus != now.bus || was.mixerBus != now.mixerBus || was.spatial != now.spatial ||
           (now.spatial && (was.minDistance != now.minDistance || was.maxDistance != now.maxDistance));
}

audio::MixerBus* FindBusIn(audio::Mixer& m, std::string_view id) {
    for (audio::MixerBus& b : m.buses) {
        if (b.id == id) return &b;
    }
    return nullptr;
}

// 効果の種類: 組み込みから、無ければプラグインが kAudioEffectPoint に差し出したものから。
const audio::EffectKind* FindEffectKind(const RuntimeRegistry* registry, std::string_view id) {
    if (const audio::EffectKind* k = audio::FindBuiltinEffect(id)) return k;
    if (!registry) return nullptr;
    for (const auto& c : registry->Contributions<audio::EffectKind>(audio::kAudioEffectPoint)) {
        if (c.item->id == id) return c.item;
    }
    return nullptr;
}

}  // namespace

float RandomizedPitch(float pitch, float semitones, float random01) {
    if (!(semitones > 0)) return pitch;
    const float u = (2.f * std::clamp(random01, 0.f, 1.f) - 1.f) * semitones;
    return pitch * std::exp2(u / 12.f);
}

// (音を出す装置はエンジンのスレッドが開く。無かったときの知らせは、エンジンの知らせとして Frame で届く)
namespace {
AudioService* gRunning = nullptr;  // (AudioService::Running)
}  // namespace

AudioService* AudioService::Running() { return gRunning; }

AudioService::AudioService(const gp::PlayHost& host) : host_(host), engine_(std::make_unique<audio::AudioEngine>(host.silent)) {
    gRunning = this;
    // 効果の種類: 組み込みと、プラグインが差し出したもの (ミキサーのファイルは種類の id で指す)。
    const RuntimeRegistry* registry = host_.registry;
    engine_->SetEffectLookup([registry](std::string_view id) { return FindEffectKind(registry, id); });
    // ゲームの設定のミキサー (Play の始めに)。
    WatchMixer(true);
    engine_->SetMixer(applied_);
    mixerDirty_ = false;
}

const audio::EffectKind* AudioService::EffectKindOf(std::string_view id) const { return FindEffectKind(host_.registry, id); }

// --- スナップショット (土台: 段階 ② の担当が中身を書く) ------------------------------------------------
bool AudioService::SetSnapshot(std::string_view, float) { return false; }
bool AudioService::BlendSnapshot(std::string_view, float, float) { return false; }
float AudioService::SnapshotWeight(std::string_view) const { return 0.f; }
std::string AudioService::CurrentSnapshot() const { return {}; }
std::vector<audio::SnapshotLayer> AudioService::SnapshotLayers() const { return {}; }
void AudioService::PreviewSnapshot(std::string_view) {}

// --- ミキサー ----------------------------------------------------------------------------------
void AudioService::WatchMixer(bool force) {
    const AssetRef ref = host_.settings ? host_.settings->mixer : AssetRef{};
    const auto now = std::chrono::steady_clock::now();
    const bool other = ref.guid != mixerGuid_;
    // 書き出したゲーム (取り込みの設定を渡さないホスト): ファイルは変わらないので、読み直さない。
    const bool fixedFiles = !host_.import;
    if (!force && !other && (mixerLive_ || fixedFiles || now - mixerLookedAt_ < kLookMixer)) return;
    mixerLookedAt_ = now;
    if (other) {
        mixerGuid_ = ref.guid;
        mixerBytes_.clear();
        mixerLive_ = false;
    }
    if (ref.Empty()) {
        if (other || force) SetBaseMixer(audio::DefaultMixer());
        return;
    }
    std::string name = host_.name ? host_.name(ref) : std::string();
    if (name.empty()) name = ref.guid;
    auto bytes = host_.asset ? host_.asset(ref) : std::nullopt;
    if (!bytes) {
        if (other || force) {
            Tell(1, std::format("音: ミキサー「{}」がありません (アセットが消えたか、書き出しに入っていません)。全体・BGM・効果音だけで鳴らします", name));
            SetBaseMixer(audio::DefaultMixer());
        }
        return;
    }
    if (*bytes == mixerBytes_) return;
    const bool first = mixerBytes_.empty();
    mixerBytes_ = std::move(*bytes);
    std::string error;
    auto mixer = audio::ReadMixer(mixerBytes_, &error);
    if (!mixer) {
        Tell(1, std::format("音: ミキサー「{}」を読めません: {}", name, error));
        if (first) SetBaseMixer(audio::DefaultMixer());
        return;
    }
    if (first) Tell(0, std::format("音: ミキサー「{}」で鳴らします (バス {} 個)", name, mixer->buses.size()));
    SetBaseMixer(std::move(*mixer));
}

void AudioService::EditMixer(const AssetRef& file, const audio::Mixer& mixer) {
    WatchMixer(false);  // (ゲームの設定のミキサーが変わったか)
    if (file.Empty() || file.guid != mixerGuid_) return;
    audio::Mixer m = mixer;
    audio::RepairMixer(m);
    mixerLive_ = true;
    SetBaseMixer(std::move(m));
}

void AudioService::SetBaseMixer(audio::Mixer mixer) {
    base_ = std::move(mixer);
    applied_ = Compose();
    mixerDirty_ = true;
}

audio::Mixer AudioService::Compose() const {
    audio::Mixer m = base_;
    for (const ScriptEdit& e : edits_) {
        audio::MixerBus* b = FindBusIn(m, e.bus);
        if (!b) continue;
        if (e.slot < 0) {
            b->volumeDb = e.value;
            continue;
        }
        if (static_cast<size_t>(e.slot) >= b->effects.size() || b->effects[static_cast<size_t>(e.slot)].kind != e.kind) continue;
        audio::EffectSlot& s = b->effects[static_cast<size_t>(e.slot)];
        if (e.name.empty()) {
            s.enabled = e.value >= 0.5f;
            continue;
        }
        auto v = std::find_if(s.values.begin(), s.values.end(), [&](const audio::EffectValue& x) { return x.name == e.name; });
        if (v == s.values.end()) {
            s.values.push_back({e.name, e.value, {}});
        } else {
            v->value = e.value;
        }
    }
    return m;
}

void AudioService::Edit(ScriptEdit edit) {
    const auto same = std::find_if(edits_.begin(), edits_.end(), [&](const ScriptEdit& e) { return e.bus == edit.bus && e.slot == edit.slot && e.name == edit.name; });
    if (same != edits_.end()) {
        *same = std::move(edit);
    } else {
        edits_.push_back(std::move(edit));
    }
    applied_ = Compose();
    mixerDirty_ = true;
}

std::string AudioService::BusIdOf(std::string_view bus) const {
    if (bus.empty()) return {};
    for (const audio::MixerBus& b : applied_.buses) {
        if (b.id == bus) return b.id;
    }
    for (const audio::MixerBus& b : applied_.buses) {
        if (b.name == bus) return b.id;
    }
    return {};
}

bool AudioService::SetBusVolumeDb(std::string_view bus, float db) {
    const std::string id = BusIdOf(bus);
    if (id.empty() || !std::isfinite(db)) return false;
    Edit({id, -1, {}, {}, std::clamp(db, -80.f, 12.f)});
    return true;
}

float AudioService::BusVolumeDb(std::string_view bus) const {
    const std::string id = BusIdOf(bus);
    const audio::MixerBus* b = id.empty() ? nullptr : audio::FindBus(applied_, id);
    return b ? b->volumeDb : 0.f;
}

float AudioService::BusLevel(std::string_view bus) const {
    const std::string id = BusIdOf(bus);
    return id.empty() ? 0.f : engine_->Meter(id).peak;
}

bool AudioService::SetEffectEnabled(std::string_view bus, int n, bool on) {
    const std::string id = BusIdOf(bus);
    const audio::MixerBus* b = id.empty() ? nullptr : audio::FindBus(applied_, id);
    if (!b || n < 0 || static_cast<size_t>(n) >= b->effects.size()) return false;
    Edit({id, n, b->effects[static_cast<size_t>(n)].kind, {}, on ? 1.f : 0.f});
    return true;
}

bool AudioService::SetEffectValue(std::string_view bus, int n, std::string_view name, float value) {
    const std::string id = BusIdOf(bus);
    const audio::MixerBus* b = id.empty() ? nullptr : audio::FindBus(applied_, id);
    if (!b || n < 0 || static_cast<size_t>(n) >= b->effects.size() || name.empty() || !std::isfinite(value)) return false;
    const std::string& kind = b->effects[static_cast<size_t>(n)].kind;
    const audio::EffectKind* k = EffectKindOf(kind);
    if (!k) return false;
    const auto param = std::find_if(k->params.begin(), k->params.end(), [&](const audio::EffectParam& p) { return p.name == name; });
    if (param == k->params.end() || param->type == audio::EffectParamType::Bus) return false;  // (バスの欄は id の文字: ファイルで)
    Edit({id, n, kind, std::string(name), value});
    return true;
}

AudioService::~AudioService() {
    if (gRunning == this) gRunning = nullptr;
    engine_.reset();  // (すべての声が止まり、デバイスが閉じる)
}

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
    // ミキサー: ゲームの設定で別のファイルにした・ファイルを保存した・エディターのパネルやスクリプトが変えた。
    WatchMixer(false);
    if (mixerDirty_) {
        engine_->SetMixer(applied_);
        mixerDirty_ = false;
    }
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
                engine_->SetPitch(s.voice, a->pitch * s.pitchFactor);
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
    // ピッチのゆらぎ: 鳴らすたびに決める (鳴っている間は同じ)。
    s.pitchFactor = c.pitchRandom > 0 ? RandomizedPitch(1, c.pitchRandom, std::uniform_real_distribution<float>(0.f, 1.f)(random_)) : 1.f;
    p.pitch = c.pitch * s.pitchFactor;
    p.loop = c.loop;
    p.bus = c.bus == AudioBus::Music ? audio::Bus::Music : audio::Bus::Effects;
    p.mixerBus = c.mixerBus;  // (空: BGM なら music、効果音なら effects)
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

// 版 2: ミキサー。
std::string_view Text(const char* s) { return s ? std::string_view(s, strnlen(s, 256)) : std::string_view(); }
int SetBusVolumeV(void* ctx, const char* bus, float db) {
    AudioService* s = ServiceOf(ctx);
    return s && s->SetBusVolumeDb(Text(bus), db) ? 1 : 0;
}
float BusVolumeV(void* ctx, const char* bus) {
    AudioService* s = ServiceOf(ctx);
    return s ? s->BusVolumeDb(Text(bus)) : 0.f;
}
float BusLevelV(void* ctx, const char* bus) {
    AudioService* s = ServiceOf(ctx);
    return s ? s->BusLevel(Text(bus)) : 0.f;
}
int SetEffectEnabledV(void* ctx, const char* bus, int n, int on) {
    AudioService* s = ServiceOf(ctx);
    return s && s->SetEffectEnabled(Text(bus), n, on != 0) ? 1 : 0;
}
int SetEffectValueV(void* ctx, const char* bus, int n, const char* name, float value) {
    AudioService* s = ServiceOf(ctx);
    return s && s->SetEffectValue(Text(bus), n, Text(name), value) ? 1 : 0;
}

constexpr RmAudioApi2 kTable2{kTable, &SetBusVolumeV, &BusVolumeV, &BusLevelV, &SetEffectEnabledV, &SetEffectValueV};

}  // namespace

const gp::ScriptApiPart& ScriptAudioPart() {
    static const gp::ScriptApiPart part{RM_PART_AUDIO, RM_PART_AUDIO_VERSION, &kTable};
    return part;
}

const gp::ScriptApiPart& ScriptAudioPart2() {
    static const gp::ScriptApiPart part{RM_PART_AUDIO, RM_PART_AUDIO_VERSION2, &kTable2};
    return part;
}

}  // namespace rm::game_x_audio
