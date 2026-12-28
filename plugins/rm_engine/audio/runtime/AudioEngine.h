#pragma once
// 音 - 音のデバイスと、その上で鳴っているものすべて (Windows 10 以降の XAudio2。3D は
// X3DAudio)。鳴らすゲーム 1 つにつき 1 つ (エディターの Play、書き出したゲーム) - それと
// アセット パネルのプレビュー用に 1 つ。
//
//   ゲームのスレッド   Play / Stop / SetPaused / SetVolume ... (速い: ほしい状態を印すだけ)
//                      Update(dt) を毎フレーム: フェード、3D (各ボイスが聞こえる方向)、終わったボイス
//   専用のスレッド     音を読み (短いものは丸ごと 1 回デコードして、その音のボイス全部で共有する。
//                      長いものは開いてストリームにする)、XAudio2 のボイスを作り、各ストリームに
//                      送り込み続ける (1/4 秒の断片を 4 つ待たせる: ゲームが 1 秒ほど止まっても途切れない)
//
// ボイスはミキサー (Mixer.h。docs/AUDIO_MIXER.md 4 章) のバスの木を通って、マスタリングボイスに入る:
//   バス 1 つ = XAudio2 のサブミックスボイス 1 つ。子は親へ送り、一番上 (master) がマスタリングボイスへ。
//               処理の段 (ProcessingStage) は 最も深い深さ - 深さ (子が親より先に計算される)
//   バスの計算 = そのサブミックスの差し込み口 (自分で書いた XAPO。xapobase.lib の CXAPOBase は使わない: ゲームの
//               exe のリンクに別のライブラリと CRT の組み合わせが要らないように) 1 つ。中身は MixGraph::Process
//               (効果を順に → 音量 (フェーダー × 消音 × 遊ぶ人の音量) → メーター)。サブミックス自身の音量は 1 のまま
//   値の変化   (フェーダー・消音・効果の使う / 値) は作り直さずに atomic で渡す (MixGraph::Update)
//   形の変化   (バス・親・効果の種類と並び) は木を作り直し、鳴っている声は新しいバスへつなぎ替える (SetOutputVoices:
//               音は途切れない。効果の尾 (リバーブの残り) は消える)。古い木は深い方から壊す
// ボイスの行き先は PlayParams::mixerBus (空: bus が BGM なら "music"、効果音なら "effects"。無い id: 全体)。
//
// 空間 (段階 ②。docs/AUDIO_MIXER.md 8 章。式は Spatial.h の 1 か所): Update の Apply が声ごとに
//   音量       頼まれた値 × フェード × 距離 (RolloffGain: 小さくなり方と自分で描く曲線) × 壁 (SetOcclusion の gain)
//   こもり     空気 (AirCutoffHz: 遠いほど高い音が消える) と壁の周波数の小さい方。声ごとの差し込み口 (自分で書いた XAPO
//              = VoiceXapo。中身は VoiceFilter: 2 次のローパス。周波数は atomic で渡し、ブロックの中で滑らかに。
//              kOpenHz 以上は素通しで、変わり目は混ぜ替える) が、その音のサンプルレートとチャンネル数で計算する
//   ドップラー 声と聞く人の速さはエンジンが出す (前のフレームとの差 ÷ dt を約 0.1 秒でならす。音の速さの 20 倍より速い
//              跳びは瞬間移動とみなして 0)。DopplerRatio をピッチに掛ける (ClampPitch)
//   空間でない声は距離・空気・ドップラー無し (壁は呼ばれれば掛かる)。PlayParams の既定は今までと同じ音 (現実・空気 0・
//   ドップラー 0)。SpatialOf が今の値を返す (テスト・デバッグ)
// 向き (段階 ③。docs/AUDIO_MIXER.md 9 章。計算は Hrtf.h の 1 か所): 出す先が 2 チャンネルのとき、空間の声は 1 つずつ自分の
//   「向きのサブミックス」(1 チャンネル・出す先のレート・処理の段 0。バスは 1 から) を通ってバスへ行く。声 → サブミックスは
//   チャンネルの平均。サブミックスの差し込み口 (自分で書いた XAPO = DirectionXapo。1 → 2 チャンネル) が Spatializer で
//   立体音響 (HRTF) か左右に振る (PanOf) を計算する (ピッチを変えた後・出す先のレートで)。HRTF を掛ける声は Update が毎フレーム
//   選ぶ (ChooseHrtf: 大きく聞こえる順に SetHrtf の上限まで。HrtfWanted が false なら無し)。ヘッドホンかは、装置を開いたときと
//   2 秒ごとに Windows (MMDevice の出す先の形) に尋ねる。
// X3DAudio は出す先が 3 チャンネル以上のとき (と向きのサブミックスを作れなかったとき) の、聞こえてくる方向 (出す行列) だけに
// 使う (その距離カーブは平ら、ドップラーも使わない)。
// ピッチ: ボイスは kMaxPitch まで作る (XAudio2 の MaxFrequencyRatio は既定で 2 で、それ以上は
// 断られる)。一時停止 = XAudio2 の Stop (位置を保つ) / Start。本当の停止はバッファを空にしてボイスも
// 壊す (どちらも、それらを持つエンジンのスレッドで)。
//
// 無音 (デバイスが無い - 音の出ない PC、テスト): ボイスは残り、鳴っているかのように時間が過ぎる
// (音は長さが過ぎれば終わる)。何も聞こえない。バスの木 (効果とメーター) は kRenderRate・2 チャンネルで作り、
// Render(frames) を呼ぶと、鳴っている声 (丸ごとデコードした音。ストリームは除く) をソフトで混ぜて同じ計算に通す
// (テストがメーターと出てきた音を見る。Update は Render を呼ばない: 装置の無い PC で余計な計算をしない)。
// 声はバスへ足す前に、装置のときと同じこもり (VoiceFilter) を通る (kRenderRate で。ピッチはドップラーを掛けた物)。
// 空間の声は、装置のときと同じに チャンネルの平均 → こもり → 同じ Spatializer (kRenderRate) で 2 チャンネルにしてから足す。
//
// 問題 (読めない音、Media Foundation が無い ...) は、呼び出し側のコンソール用に取っておく
// (TakeMessages): 日本語で、音ごとに 1 回。

#include "base/Math.h"
#include "core/asset/ImportSettings.h"
#include "rm_engine/audio/runtime/Decoder.h"
#include "rm_engine/audio/runtime/Hrtf.h"
#include "rm_engine/audio/runtime/MixGraph.h"
#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/audio/runtime/Spatial.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace rm::audio {

enum class Bus : uint8_t { Effects, Music };
// 音の読み方 (取り込みの設定 ストリーミング): 長いものはストリーム、短いものは丸ごとデコード。
enum class StreamMode : uint8_t { Auto, Always, Never };
inline constexpr double kStreamLongerThan = 10.0;  // 秒 (Auto)

// 鳴らす音: ファイルのバイト列と取り込みの設定。
struct SoundSource {
    Bytes bytes;
    std::string key;   // 同じキー = 同じ音 (1 回だけデコード): そのアセットの id
    std::string name;  // メッセージ用 (ファイルの名前)
    float assetVolume = 1;
    StreamMode stream = StreamMode::Auto;
    double loopStart = 0, loopEnd = 0;  // 秒 (loopEnd が 0: 終わりまで)
};

// 音の取り込みの設定 (.meta: 音量・ストリーミング・ループの点) をその音に反映する。
void ApplyImport(SoundSource& sound, const asset::SoundImport& import);

struct PlayParams {
    Bus bus = Bus::Effects;
    // ミキサーのバスの id。空: bus が BGM なら "music"、効果音なら "effects"。ミキサーに無い id: 全体 ("master")。
    std::string mixerBus;
    float volume = 1;   // 頼まれた値 (0..4)
    float pitch = 1;
    bool loop = false;
    bool spatial = false;  // `position` から聞こえる (3D / 2D 距離で減衰)
    Vec3 position{0, 0, 0};
    float minDistance = 1, maxDistance = 30;
    // 段階 ② (Spatial.h): 小さくなり方・自分で描く曲線・空気のこもり (0..1)・ドップラー (強さ 0: なし)。spatial のときだけ。
    Rolloff rolloff = Rolloff::Inverse;
    std::vector<CurvePoint> curve;
    float airAbsorption = 0;
    float doppler = 0;
    // 段階 ③ (Hrtf.h): 立体音響 (HRTF) の候補。spatial のときだけ。掛かるのは SetHrtf が使うときで、大きく聞こえる順に上限まで。
    bool hrtf = false;
    double fadeIn = 0;   // 秒
    bool paused = false;  // 一時停止にして作る (ゲームが一時停止中の AudioSource)
    double startAt = 0;   // 鳴り始める所 (秒。音の長さより後ろ: 始めから)
};

class AudioEngine {
public:
    using VoiceId = uint64_t;  // 0: なし

    explicit AudioEngine(bool silent = false);
    ~AudioEngine();  // すべて止まる (戻るときにはボイスもスレッドも無くなっている)
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    // 音を出す装置を使えているか。装置はエンジンのスレッドが開くので、作ってすぐ (数十 ms) は false。
    bool HasDevice() const;

    VoiceId Play(const SoundSource& sound, const PlayParams& params);
    void Stop(VoiceId id, double fadeOut = 0);
    void SetPaused(VoiceId id, bool paused);
    void SetVolume(VoiceId id, float volume);
    void SetPitch(VoiceId id, float pitch);
    void SetPosition(VoiceId id, Vec3 position);
    // 今鳴っている所 (秒。くり返しは輪の中に戻した値)。読み込み中・無い声: 負。
    double PositionOf(VoiceId id) const;
    bool IsPlaying(VoiceId id) const;  // まだある (読み込み中、鳴っている、一時停止中、フェードアウト中)

    // --- 空間 (段階 ②。docs/AUDIO_MIXER.md 8 章) ---
    // 距離の設定 (`params` の spatial・minDistance・maxDistance・rolloff・curve・airAbsorption・doppler・hrtf だけ使う) を、
    // 鳴らし直さずに変える。
    void SetDistanceModel(VoiceId id, const PlayParams& params);
    // 壁 (オクルージョン / オブストラクション): 音量に掛ける倍率と、こもりの周波数 (Hz。kOpenHz 以上: こもらない)。
    // 呼ぶ側 (AudioService) が光線から作って滑らかにした値。始めは {1, kOpenHz}。
    void SetOcclusion(VoiceId id, Muffle muffle);
    // 声の今の空間の値 (テスト・デバッグ): 距離の大きさ・こもり (空気と壁の小さい方)・ドップラーの倍率。無い声: 既定のまま。
    struct SpatialFacts {
        float distanceGain = 1;
        float cutoffHz = kOpenHz;
        float doppler = 1;
        Muffle wall;
        // 段階 ③: 聞く人から見た向きと、立体音響が掛かっているか (0: 左右に振る / 1: HRTF。選んだ目標)。
        Direction direction;
        float hrtf = 0;
    };
    SpatialFacts SpatialOf(VoiceId id) const;

    // --- 立体音響 (段階 ③。docs/AUDIO_MIXER.md 9 章) ---
    // いつ掛けるか (HrtfWanted: Auto は出す先がヘッドホンのとき) と、同時に掛ける声の数の上限。始めは Auto・32。
    void SetHrtf(HrtfMode mode, int maxVoices);
    struct HrtfStatus {
        HrtfMode mode = HrtfMode::Auto;
        int maxVoices = 32;
        bool headphones = false;  // Windows が出す先をヘッドホン (ヘッドセット) と言う
        int outChannels = 2;      // 出す先のチャンネル数
        bool active = false;      // 今掛けている (HrtfWanted)
        int voices = 0;           // 今 HRTF の声の数
    };
    HrtfStatus Hrtf() const;
    // 聞く人 (ゲームのカメラ)。3D 空間と同じ右手系、Y が上 (2D のゲーム: z = 0)。
    void SetListener(Vec3 position, Vec3 forward, Vec3 up);
    // 遊ぶ人の音量 (全体・BGM・効果音): master・music・effects のバスに、フェーダーとは別に掛ける。
    void SetVolumes(float master, float music, float effects);
    void PauseAll(bool paused);  // ゲームが一時停止 (⏸): どのボイスも位置を保つ
    void StopAll();              // すぐに (■: そのあとは何も聞こえない)
    size_t Voices() const;

    // --- ミキサー (docs/AUDIO_MIXER.md 4 章) ---
    // 鳴らすミキサー (RepairMixer してから使う)。形が同じなら値だけ渡し (すぐ聞こえる)、違えば木を作り直す。
    // 始めは DefaultMixer。装置を開く前に呼んでもよい (開いたときにこれで作る)。
    void SetMixer(const Mixer& mixer);
    // 効果の種類の探し方 (組み込み + プラグインのもの)。既定: FindBuiltinEffect。変えると木を作り直す。
    void SetEffectLookup(EffectLookup lookup);
    // バスごとのメーター (ミキサーの並び。全体が先頭)。無いバス: peak 0。
    std::vector<BusMeter> Meters() const;
    BusMeter Meter(std::string_view busId) const;
    // バス `busId` の `slot` 番目の効果の見せる値 (Effect::Readout。例: オートチューンの測った高さ)。入れた数 (無い: 0)。
    int EffectReadout(std::string_view busId, int slot, std::span<float> out) const;
    // 声の行き先のバスの id (無い声: 空) と今のピッチ (無い声: 0)。
    std::string BusOf(VoiceId id) const;
    float PitchOf(VoiceId id) const;

    // 無音のときだけ: 鳴っている声を `frames` フレーム (kRenderRate) 分ソフトで混ぜ、バスの木 (効果・音量・メーター) に
    // 通す。`out` (frames × kRenderChannels、null 可) に全体の音。返す: 混ぜたフレーム数 (装置を使っているとき 0)。
    // 声の時間は進めない (声が終わるのは今までどおり Update の時間): テストと、装置の無いときのメーター用。
    static constexpr int kRenderRate = 48000;
    static constexpr int kRenderChannels = 2;
    size_t Render(size_t frames, float* out = nullptr);

    void Update(double dt);
    std::vector<std::string> TakeMessages();

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace rm::audio
