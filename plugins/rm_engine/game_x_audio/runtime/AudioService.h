#pragma once
// ゲーム制作 × 音 - 1 回の Play (ゲームの) の音: ゲーム制作 の PlayService
// (game_production/runtime/PlayServices.h)。ゲームが動き始めるときに作り、■ で消える。
// その AudioEngine (rm_engine/audio) も一緒に消えるので、そのあとは何も聞こえない。
//
// 毎フレーム (スクリプトとシステムのあとで):
//   音量              ゲーム設定の 音量 (全体・BGM・効果音)、またはスクリプトが決めた値
//   聞く人            ゲームのカメラ (どこにいて何を見ているか: 空間の PlaceInfo)
//   音源 部品         新しいもの (Play、切り替えたシーン、オンにした、生成した) は
//                     始めから鳴らす なら鳴り始める。なくなったもの (削除、オフ) は止まる
//                     (フェードつき)。他は 音量 / ピッチ と、エンティティの場所に追従する。
//                     鳴っている間に 音・ループ・鳴らす先・距離 が変わったら、新しい値で鳴らし直す
// 音楽 (BGM): 同時に 1 つ。1 つ始めると前のものがフェードアウトする (クロスフェード)。同じ音が
// もう音楽として鳴っていれば、そのまま続く (同じ BGM のシーンに切り替えても、また始めない)。
//
// 音はホスト (PlayHost::asset) から来る: エディターは .meta つきのファイル、ゲームは
// .rmsound (SoundPack.h)。どの音も 1 回の Play で一度だけ読む。
//
// ミキサー (docs/AUDIO_MIXER.md): ゲームの設定の「ミキサー」(.rmmixer。空: DefaultMixer) を Play の始めに読み、
// ときどき (kLookMixer) 読み直す (保存したらすぐ聞こえる。書き出したゲームは読み直さない)。エディターのミキサーの
// パネルは、保存する前の編集を EditMixer で渡す (Play 中に動かしたフェーダーがすぐ聞こえる)。スクリプトの変更
// (rm::Audio::SetBusVolume ...) はその上に重ねる (ファイルを編集しても消えない。保存はしない)。
// 音源は mixerBus のバスへ (空: 鳴らす先が BGM なら music、効果音なら effects)。ピッチのゆらぎ (pitchRandom) は
// 鳴らすたびに ×2^(u/12)、u は [-pitchRandom, +pitchRandom] で一様。

#include "rm_engine/audio/runtime/AudioEngine.h"
#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"

#include <chrono>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rm::game_x_audio {

inline constexpr char kAudioServiceName[] = "rm_engine.game_x_audio.audio";
inline constexpr std::chrono::milliseconds kLookMixer{500};  // ミキサーのファイルを読み直す間隔 (エディター)

// ピッチのゆらぎ: `pitch` × 2^(u/12)、u = (2 × `random01` - 1) × `semitones` (random01 は 0..1 の一様な数)。
float RandomizedPitch(float pitch, float semitones, float random01);

class AudioService final : public game_production::PlayService, public game_production::SoundPlayer {
public:
    using VoiceId = audio::AudioEngine::VoiceId;
    enum class BusVolume { Master = 0, Music = 1, Effects = 2 };

    explicit AudioService(const game_production::PlayHost& host);
    ~AudioService() override;

    void Frame(const game_production::PlayFrame& f) override;
    void SetPaused(bool paused) override;
    // シーンが切り替わった: 前のシーンのすべての 音源 が止まる (フェードつき)。その音楽は、新しい
    // シーンが同じ音を音楽として始めるときだけ続く (次の Frame が決める)。残す物 (`kept`) の音源は鳴り続ける。
    void SceneSwitched(std::span<const int> kept) override;
    // 裏で読んだシーンの音源の音を先に開く (鳴らすときと同じ Sound)。
    game_production::PrepareCount Prepare(const game_production::Scene& scene, double until) override;

    // 他のサービスの音 (ゲームの UI のボタン): 1 回だけ、効果音のバスで。
    void PlaySound(const AssetRef& sound, float volume) override { PlayOnce(sound, volume, 1, nullptr); }
    float MusicVolume() const override { return Volume(BusVolume::Master) * Volume(BusVolume::Music); }

    // --- スクリプトが頼むこと (RMAudio.h) ---
    VoiceId PlayOnce(const AssetRef& sound, float volume, float pitch, const Vec3* position);
    void Stop(VoiceId voice, float fade);
    bool Playing(VoiceId voice) const;
    void PlayMusic(const AssetRef& sound, float volume, float fade);
    void StopMusic(float fade);
    void SetVolume(BusVolume bus, float volume);
    float Volume(BusVolume bus) const;
    // エンティティの (最初の) 音源。ないときは false。
    bool SourcePlay(game_production::Scene& scene, int entity);
    bool SourceStop(game_production::Scene& scene, int entity);
    bool SourcePause(game_production::Scene& scene, int entity, bool paused);
    bool SourcePlaying(game_production::Scene& scene, int entity);

    // --- ミキサー (docs/AUDIO_MIXER.md) ---
    // 今鳴らしているミキサー (ファイル、またはエディターが渡した編集中のものに、スクリプトの変更を重ねたもの)。
    const audio::Mixer& CurrentMixer() const { return applied_; }
    // エディターのミキサーのパネル: ファイル `file` の、保存する前の編集 `mixer` を鳴らす (ゲームの設定のミキサーが
    // `file` のときだけ。ほかのファイル: 何もしない)。値だけの変化はすぐ聞こえ、バス・効果の足し引きは木を作り直す。
    // ゲームの設定のミキサーが変わるまで、ファイルを読み直すよりこちらが勝つ。
    void EditMixer(const AssetRef& file, const audio::Mixer& mixer);
    // 同じこと、Play の始めに読んだゲームの設定のミキサーのファイルへ (エディターのミキサーのパネル: パネルが開くのも
    // ゲームの設定のミキサー)。ミキサーのファイルを選んでいなかった: 何もしない。
    void EditPlayingMixer(const audio::Mixer& mixer) { EditMixer(AssetRef{mixerGuid_}, mixer); }
    // 今動いている (一番新しく作った) 音のサービス。無い: null。エディターのミキサーのパネルが Play 中の音へ
    // つなぐため (エディターの Play は 1 度に 1 つ。主のスレッドだけで使う)。
    static AudioService* Running();
    // ミキサーのパネルのメーター (Play 中、毎フレーム呼んでよい): バスごとのピーク・RMS (倍率。1 = 0 dBFS。
    // ミキサーの並び = CurrentMixer().buses と同じ順。全体が先頭)。音が出ていない間は 0 に向かって下がる。
    std::vector<audio::BusMeter> BusLevels() const { return engine_->Meters(); }
    // バスの名前か id から id (id を先に見る。無い: 空)。
    std::string BusIdOf(std::string_view bus) const;
    // スクリプト (RMAudio.h の rm::Audio::SetBusVolume ...)。無いバス・効果・欄: false / 0。
    bool SetBusVolumeDb(std::string_view bus, float db);
    float BusVolumeDb(std::string_view bus) const;
    float BusLevel(std::string_view bus) const;  // 今のピーク (倍率)
    bool SetEffectEnabled(std::string_view bus, int n, bool on);
    bool SetEffectValue(std::string_view bus, int n, std::string_view name, float value);
    // 効果の種類 (組み込み + プラグインが kAudioEffectPoint に差し出したもの。無い: null)。
    const audio::EffectKind* EffectKindOf(std::string_view id) const;

    // --- スナップショット (段階 ②。docs/AUDIO_MIXER.md 8 章) ---
    // 重ねる順: ファイルのミキサー → スクリプトの変更 → 切り替え (SetSnapshot) → 重ね (BlendSnapshot。頼んだ順) →
    // 音の環境 (優先の低い順。同じ: エンティティの id 順) → エディターの試し聞き (PreviewSnapshot)。
    // 切り替え: `idOrName` へ `fade` 秒 (負: そのスナップショットの「切り替えの秒数」) で移る (前のものは同じ秒数で抜ける)。
    // 空: 何も掛けない状態へ。無いスナップショット: false。
    bool SetSnapshot(std::string_view idOrName, float fade = -1);
    // 重ね: `idOrName` の重みを `fade` 秒で `weight` (0..1) へ (0 にすると抜ける)。無い: false。
    bool BlendSnapshot(std::string_view idOrName, float weight, float fade = -1);
    // 今そのスナップショットが掛かっている重み (切り替え・重ね・音の環境のうち一番大きい物。無い: 0)。
    float SnapshotWeight(std::string_view idOrName) const;
    // 今の切り替え先 (SetSnapshot。空: なし)。
    std::string CurrentSnapshot() const;
    // 今掛けている層 (重ねる順。重み 0 の物は除く): デバッグ パネルとミキサーのパネルが見せる。
    std::vector<audio::SnapshotLayer> SnapshotLayers() const;
    // エディターのミキサーのパネル: そのスナップショットを重み 1 で一番上に掛けて聞く (空: やめる)。Play の中だけ。
    void PreviewSnapshot(std::string_view id);

    audio::AudioEngine& Engine() { return *engine_; }

    // エディターの デバッグ パネル用: デバイス、鳴っている声、知っている 音源、音楽のファイル
    // (空: なし)、今の音量。
    struct Facts {
        bool device = false;
        size_t voices = 0;
        size_t sources = 0;
        std::string music;
        float master = 1, musicVolume = 1, effects = 1;
    };
    Facts DebugFacts() const;
    VoiceId Music() const { return music_; }

private:
    struct Source {
        int entity = 0;
        VoiceId voice = 0;
        float fade = 0;
        bool paused = false;  // スクリプトによる
        // 始めから鳴らす はもう済んだ (Frame が見た、またはスクリプトが Play / Stop した)。false: BeginPlay の
        // スクリプトが Pause で作っただけ。
        bool settled = false;
        AudioSource started;  // 鳴らし始めたときの値 (音・ループ・鳴らす先・距離が変わったら鳴らし直す)
        float pitchFactor = 1;  // 鳴らし始めたときのピッチのゆらぎ (毎フレームのピッチにも掛ける)
    };
    // スクリプトのミキサーの変更 (ファイルのミキサーの上に重ねる)。slot < 0: バスの音量 (dB)。name が空: 効果の使う。
    struct ScriptEdit {
        std::string bus;
        int slot = -1;
        std::string kind;  // その番号の効果の種類 (並びが変わって別の効果になったら、もう掛けない)
        std::string name;
        float value = 0;
    };
    using SourceKey = std::pair<const void*, int>;  // 部品のオブジェクトとそのエンティティ
    struct KeyHash {
        size_t operator()(const SourceKey& k) const { return std::hash<const void*>()(k.first) ^ (static_cast<size_t>(k.second) * 0x9E3779B97F4A7C15ull); }
    };

    const audio::SoundSource* Sound(const AssetRef& ref);
    VoiceId StartSource(const AudioSource& c, Source& s, game_production::Scene& scene);
    VoiceId StartMusic(const AssetRef& sound, audio::PlayParams params, double fade, const void* owner);
    void StopVoice(Source& s);
    std::pair<AudioSource*, Source*> SourceOf(game_production::Scene& scene, int entity);
    void Tell(int level, const std::string& text);
    void WatchMixer(bool force);
    void SetBaseMixer(audio::Mixer mixer);
    void Edit(ScriptEdit edit);
    audio::Mixer Compose() const;

    const game_production::PlayHost& host_;
    // ミキサー: ファイル (かエディター) のもの、スクリプトの変更、それを重ねて鳴らしているもの。
    audio::Mixer base_ = audio::DefaultMixer();
    std::vector<ScriptEdit> edits_;
    audio::Mixer applied_ = audio::DefaultMixer();
    bool mixerDirty_ = false;  // applied_ をまだエンジンに渡していない
    std::string mixerGuid_;    // 読んだファイル (ゲームの設定のミキサー)
    std::string mixerBytes_;   // その中身 (変わったら読み直す)
    bool mixerLive_ = false;   // エディターが渡した編集中のものを鳴らしている (ファイルを読み直さない)
    std::chrono::steady_clock::time_point mixerLookedAt_{};
    std::mt19937 random_{std::random_device{}()};
    std::unique_ptr<audio::AudioEngine> engine_;
    std::unordered_map<std::string, std::optional<audio::SoundSource>> sounds_;  // アセット id ごと (nullopt: 読めない)
    std::unordered_map<SourceKey, Source, KeyHash> sources_;
    float scriptVolume_[3] = {-1, -1, -1};  // スクリプトが決めた値 (< 0: ゲーム設定のもの)
    // 音楽: その声、その音、始めたもの (音源のオブジェクト。null: スクリプト)、そのシーンが
    // なくなったか (SceneSwitched: 引き継がれなければ次の Frame で止める)。
    VoiceId music_ = 0;
    std::string musicSound_;
    const void* musicOwner_ = nullptr;
    bool musicOrphan_ = false;
    float musicFade_ = 0;
};

// スクリプトの部分 (RMAudioAbi.h): ゲーム制作 の kScriptApiPoint に出す。
const game_production::ScriptApiPart& ScriptAudioPart();
// 版 2: 版 1 のすべてと、ミキサー (バスの音量・メーター・効果の使う / 値)。
const game_production::ScriptApiPart& ScriptAudioPart2();

}  // namespace rm::game_x_audio
