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
//
// 段階 ② 空間と状態 (docs/AUDIO_MIXER.md 8 章):
//   スナップショット  毎フレーム、層を 重ねる順 (下の SetSnapshot の前のコメント) に並べ、重み 0 の物を除いて
//                     audio::ApplySnapshots で重ね、変わったときだけエンジンへ (値だけの変化: 木を作り直さない)。
//                     切り替え・重ねのフェードは PlayFrame::dt (実際の秒数。時間の倍率を掛けない) で進む: ゲームが
//                     自分で止まっている間 (rm::SetTimeScale(0) のポーズ画面) も「ポーズ」のスナップショットが
//                     フェードインする。エディターの ⏸ (Frame が来ない) の間は進まない。
//   音の環境          有効なエンティティの「音の環境」ごとに、聞く人 (ゲームのカメラ) での重み (ZoneWeightAt) で
//                     その範囲のスナップショットを重ねる。2D の物 (Transform 2D) は z を見ない。カメラが無い: 掛けない
//   音源の距離        小さくなり方・曲線・空気のこもり・ドップラー (DistanceParams) を鳴らすときに渡し、鳴っている間に
//                     変わったら SetDistanceModel (鳴らし直さない。鳴らし直すのは 音・ループ・鳴らす先 が変わったとき)
//   壁                「壁でこもる」音源は kRayEvery フレームに 1 回 (音源ごとにずらす)、口 kSoundRayPoint の最初の
//                     答え手に光線を尋ねる: 音源 → 聞く人の真ん中 1 本と、音源を kRayOffset だけ横・上下にずらした
//                     4 本 (2D の物: 平面の中の横 2 本だけ。計 3 本)。audio::WallMuffle が目標、毎フレーム
//                     audio::SmoothMuffle で近づけて SetOcclusion。聞こえなくなる距離より遠い音源は光線を飛ばさない
//                     (前の目標のまま)。答え手が無い・壁でこもるを外した: こもらない (一度だけ Muffle{} を送る)。
//
// 段階 ③ 立体音響 (HRTF。docs/AUDIO_MIXER.md 9 章):
//   いつ掛けるか      ゲームの設定の「立体音響」(使う・同時に掛ける数) を Play の始めと、変わったフレームにエンジンへ
//                     (AudioEngine::SetHrtf)。スクリプトの SetHrtf (遊ぶ人の設定画面) はゲームの設定より強い。この Play の
//                     間だけ (■ でサービスごと消えるので、次の Play はゲームの設定から)
//   音源              音源の「立体音響」は、距離で小さくする音のときだけ PlayParams::hrtf に (DistanceParams)。鳴っている間に
//                     変わったら、ほかの距離の設定と同じく SetDistanceModel (鳴らし直さない)。スクリプトの PlayAt (場所から
//                     鳴らす 1 回の音) は いつも候補 (音源の既定と同じ)

#include "rm_engine/audio/runtime/AudioEngine.h"
#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_x_audio/runtime/AudioSource.h"

#include <chrono>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rm::game_x_audio {

struct SoundRayInfo;  // (SoundRay.h)

inline constexpr char kAudioServiceName[] = "rm_engine.game_x_audio.audio";
inline constexpr std::chrono::milliseconds kLookMixer{500};  // ミキサーのファイルを読み直す間隔 (エディター)
inline constexpr unsigned kRayEvery = 4;       // 壁の光線: 音源ごとにこのフレーム数に 1 回
inline constexpr float kRayOffset = 0.5f;      // 壁の光線: まわりの光線の出どころを音源からずらす幅 (単位)

// ピッチのゆらぎ: `pitch` × 2^(u/12)、u = (2 × `random01` - 1) × `semitones` (random01 は 0..1 の一様な数)。
float RandomizedPitch(float pitch, float semitones, float random01);
// 音源の距離の設定 (spatial・そのままの距離・聞こえなくなる距離・小さくなり方・曲線・空気のこもり・ドップラー。
// ドップラーはオフなら 0、オンなら強さ。立体音響は距離で小さくするときだけ)。鳴らすとき (PlayParams) と鳴っている間の
// SetDistanceModel の両方がこれを使う。
audio::PlayParams DistanceParams(const AudioSource& source);
// ゲームの設定の「立体音響」の「使う」を、エンジンの掛け方に。
audio::HrtfMode HrtfModeOf(game_production::HrtfSetting setting);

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
    float MusicVolume() const override { return HeardVolume(BusVolume::Master) * HeardVolume(BusVolume::Music); }

    // --- スクリプトが頼むこと (RMAudio.h) ---
    VoiceId PlayOnce(const AssetRef& sound, float volume, float pitch, const Vec3* position);
    void Stop(VoiceId voice, float fade);
    bool Playing(VoiceId voice) const;
    void PlayMusic(const AssetRef& sound, float volume, float fade);
    void StopMusic(float fade);
    void SetVolume(BusVolume bus, float volume);
    float Volume(BusVolume bus) const;
    // 遊ぶ人の音量 (0..1。プラグイン「アクセシビリティ」のつなぎが書く。既定 1): ゲームの設定 / スクリプトの音量 (Volume) に掛ける。
    // Volume (スクリプトが読み戻す値) には入れない。
    void SetPlayerVolume(BusVolume bus, float volume);
    float PlayerVolume(BusVolume bus) const;
    // 聞こえる大きさ: Volume × PlayerVolume。
    float HeardVolume(BusVolume bus) const { return Volume(bus) * PlayerVolume(bus); }
    // エンティティの (最初の) 音源。ないときは false。
    bool SourcePlay(game_production::Scene& scene, int entity);
    bool SourceStop(game_production::Scene& scene, int entity);
    bool SourcePause(game_production::Scene& scene, int entity, bool paused);
    bool SourcePlaying(game_production::Scene& scene, int entity);

    // 音源の今の声 (0: 鳴っていない・音源が無い) と、今送っている壁のこもり (テスト・デバッグ)。
    VoiceId SourceVoice(const game_production::Scene& scene, int entity) const;
    audio::Muffle SourceMuffle(const game_production::Scene& scene, int entity) const;

    // --- 音の字幕 (プラグイン「アクセシビリティ」のつなぎが読む。docs/ACCESSIBILITY.md 2-c) ---
    // 字幕のある音 (音の取り込みの設定の「字幕」) が鳴り始めた。`placed`: 場所のある音 (`at`。`flat`: 2D の物)。
    struct HeardSound {
        std::string caption, who;
        bool placed = false;
        Vec3 at{};
        bool flat = false;
    };
    // 覚えるかどうか (既定: 覚えない。読む人がいないときに溜めない)。
    void ListenForCaptions(bool on) {
        captionsWanted_ = on;
        if (!on) heard_.clear();
    }
    // 前に読んでから鳴り始めた物 (鳴った順)。読むと空になる。
    std::vector<HeardSound> TakeHeard() { return std::exchange(heard_, {}); }

    // --- ミキサー (docs/AUDIO_MIXER.md) ---
    // 今鳴らしているミキサー (ファイル、またはエディターが渡した編集中のものに、スクリプトの変更と、スナップショットの
    // 層を重ねたもの)。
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
    // ミキサーのパネルの「測った高さ」: バス `busId` の `slot` 番目の効果の見せる値 (入れた数。無い: 0)。
    int EffectReadout(std::string_view busId, int slot, std::span<float> out) const { return engine_->EffectReadout(busId, slot, out); }
    // バスの名前か id から id (id を先に見る。無い: 空)。
    std::string BusIdOf(std::string_view bus) const;
    // スクリプト (RMAudio.h の rm::Audio::SetBusVolume ...)。無いバス・効果・欄: false / 0。
    // BusVolumeDb はスナップショットを掛ける前の値 (ファイル + スクリプトの変更): スクリプトが自分で変えた値を読み
    // 戻せる (BusVolume - 3 を SetBusVolume しても、スナップショットの分が積もらない)。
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
    // 今そのスナップショットが掛かっている重み (切り替え・重ね・音の環境・試し聞きのうち一番大きい物。無い: 0)。
    float SnapshotWeight(std::string_view idOrName) const;
    // 今の切り替え先の id (SetSnapshot。空: なし)。
    std::string CurrentSnapshot() const;
    // 今掛けている層 (重ねる順。重み 0 の物は除く): デバッグ パネルとミキサーのパネルが見せる。
    std::vector<audio::SnapshotLayer> SnapshotLayers() const;
    // エディターのミキサーのパネル: そのスナップショットを重み 1 で一番上に掛けて聞く (空: やめる)。Play の中だけ。
    void PreviewSnapshot(std::string_view id);

    // --- 立体音響 (段階 ③。docs/AUDIO_MIXER.md 9 章) ---
    // スクリプト (遊ぶ人の設定画面): ゲームの設定の「使う」より強い。この Play の間だけ。すぐエンジンへ。
    void SetHrtf(audio::HrtfMode mode);
    // 今の掛け方 (スクリプトが決めた物、無ければゲームの設定の物)。
    audio::HrtfMode HrtfSetting() const;
    // 今掛けているか (AudioEngine::Hrtf().active: いつも → 出す先が 2 チャンネル、自動 → さらにヘッドホン)。
    bool HrtfActive() const;

    audio::AudioEngine& Engine() { return *engine_; }

    // エディターの デバッグ パネル用: デバイス、鳴っている声、知っている 音源、音楽のファイル
    // (空: なし)、今の音量。
    struct Facts {
        bool device = false;
        size_t voices = 0;
        size_t sources = 0;
        std::string music;
        float master = 1, musicVolume = 1, effects = 1;
        std::string snapshot;  // 今の切り替え先の名前 (空: なし)
        size_t layers = 0;     // 今掛けているスナップショットの層の数 (切り替え・重ね・音の環境・試し聞き)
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
        AudioSource started;  // 鳴らし始めたときの値 (音・ループ・鳴らす先が変わったら鳴らし直す。距離は SetDistanceModel)
        float pitchFactor = 1;  // 鳴らし始めたときのピッチのゆらぎ (毎フレームのピッチにも掛ける)
        // 壁: 光線から作った目標、滑らかにした今の値、声に送った値とその声 (声が変われば送り直す)、光線を飛ばしたか。
        audio::Muffle wallTarget, muffle, sent;
        VoiceId sentVoice = 0;
        bool rayed = false;
    };
    // 切り替え・重ねの 1 枚: スナップショットの id、今の重み、目標、1 秒に動く量 (0: すぐ)。
    struct Fade {
        std::string id;
        float weight = 0, target = 0, rate = 0;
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
    // スナップショットの層を並べ直し、変わっていれば (か `force`) applied_ を作り直してエンジンへ渡す印を付ける。
    void ApplyLayers(bool force);
    // フェード: `f` を `seconds` 秒 (0 以下: すぐ) で `target` へ向ける / dt だけ進めて、抜けきった物を除く。
    static void Aim(Fade& f, float target, float seconds);
    static void Advance(std::vector<Fade>& list, float dt);
    const Source* FindSource(const game_production::Scene& scene, int entity) const;
    void FindZones(game_production::Scene& scene, const Vec3* ear);
    void Occlude(const AudioSource& a, Source& s, game_production::Scene& scene, const Vec3* ear, int listener, const SoundRayInfo* ray, float dt);
    // 立体音響の掛け方と同時に掛ける数 (HrtfSetting とゲームの設定) を、前に送った物と違えばエンジンへ (`force`: いつも)。
    void ApplyHrtf(bool force);
    // 音の字幕: 字幕のある音が鳴り始めた (ListenForCaptions のときだけ覚える)。
    void Heard(const AssetRef& sound, const Vec3* at, bool flat);

    const game_production::PlayHost& host_;
    // ミキサー: ファイル (かエディター) のもの、スクリプトの変更、その 2 つを重ねた物、さらにスナップショットの層を
    // 重ねて鳴らしているもの。
    audio::Mixer base_ = audio::DefaultMixer();
    std::vector<ScriptEdit> edits_;
    audio::Mixer composed_ = audio::DefaultMixer();
    audio::Mixer applied_ = audio::DefaultMixer();
    audio::EffectLookup lookup_;  // 効果の種類 (組み込み + プラグイン)。エンジンと ApplySnapshots が使う
    // スナップショット: 切り替え (抜けていく物と今の物。今の物が最後)、その id、重ね (頼んだ順)、音の環境 (毎フレーム
    // 作る。優先の低い順)、試し聞き、今掛けている層 (重ねる順。重み 0 の物・無い id は除く)。
    std::vector<Fade> switch_;
    std::string switchTo_;
    std::vector<Fade> blends_;
    std::vector<audio::SnapshotLayer> zones_;
    std::string preview_;
    std::vector<audio::SnapshotLayer> layers_;
    unsigned frames_ = 0;  // Frame の回数 (壁の光線をずらす)
    bool mixerDirty_ = false;  // applied_ をまだエンジンに渡していない
    std::string mixerGuid_;    // 読んだファイル (ゲームの設定のミキサー)
    std::string mixerBytes_;   // その中身 (変わったら読み直す)
    bool mixerLive_ = false;   // エディターが渡した編集中のものを鳴らしている (ファイルを読み直さない)
    std::chrono::steady_clock::time_point mixerLookedAt_{};
    std::mt19937 random_{std::random_device{}()};
    std::unique_ptr<audio::AudioEngine> engine_;
    std::unordered_map<std::string, std::optional<audio::SoundSource>> sounds_;  // アセット id ごと (nullopt: 読めない)
    std::unordered_map<std::string, std::pair<std::string, std::string>> captions_;  // アセット id ごとの字幕と誰の音か (字幕のある物だけ)
    bool captionsWanted_ = false;
    std::vector<HeardSound> heard_;
    std::unordered_map<SourceKey, Source, KeyHash> sources_;
    float scriptVolume_[3] = {-1, -1, -1};  // スクリプトが決めた値 (< 0: ゲーム設定のもの)
    float playerVolume_[3] = {1, 1, 1};     // 遊ぶ人の音量 (アクセシビリティ)
    // 立体音響: スクリプトが決めた掛け方 (無い: ゲームの設定のもの) と、エンジンに送った掛け方・数。
    std::optional<audio::HrtfMode> scriptHrtf_;
    audio::HrtfMode sentHrtf_ = audio::HrtfMode::Auto;
    int sentHrtfVoices_ = 0;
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
// 版 3: 版 2 のすべてと、スナップショット (切り替え・重ね・今の重み)。
const game_production::ScriptApiPart& ScriptAudioPart3();
// 版 4: 版 3 のすべてと、立体音響 (遊ぶ人の掛け方・今の掛け方・今掛けているか)。
const game_production::ScriptApiPart& ScriptAudioPart4();

}  // namespace rm::game_x_audio
