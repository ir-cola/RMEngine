#pragma once
// 音 - 効果 (docs/AUDIO_MIXER.md 3 章): バスに順に掛ける音の計算。計算は自分で書く (純粋: XAudio2 を知らない。
// テストでき、作曲のソフトが音をファイルに書き出すときも同じ計算で同じ音になる)。XAudio2 へは AudioEngine が
// バスごとに 1 つの差し込み口 (XAPO) で渡す。
//
//   EffectKind    種類: id (ミキサーのファイルに保存: 出荷したら変えない)・名前・欄 (EffectParam の並び)・作る関数
//   Effect        1 つのバスに掛かっている 1 つの効果の計算 (状態を持つ: フィルターの記憶・残響の尾)
//   EffectContext 計算の外から読むもの (ほかのバスの今の大きさ: ダッキング = サイドチェイン)
//
// 組み込みの種類は BuiltinEffects() (段階 ①: イコライザー・ハイパス・ローパス・リバーブ・ディレイ・コンプレッサー・
// リミッター・ダッキング。④ 色づけ: コーラス・フランジャー・フェイザー・トレモロ・歪み 3 種・ビットクラッシャー・パン・
// ステレオイメージャー)。ほかのプラグインは kAudioEffectPoint に EffectKind を差し出して種類を足せる。
//
// 呼ぶ順 (音のスレッドで。ゲームのスレッドからは呼ばない):
//   Prepare(sampleRate, channels) → (Set(values) → Process(samples, frames, ctx))... → Reset() (止めたとき)
// Set は値が変わったときだけ。値は EffectKind::params の順 (bus の欄は EffectContext のバスの番号 (float) になる)。
// Process は交互に並んだ float (L R L R …) をその場で書き換える。急な値の変化で音がぷつっとしないよう、効果が
// 自分で滑らかにする (目安 20 ms)。

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string_view>

namespace rm::audio {

namespace text {
// 画面に出す日本語 (エディターが Tr を通して見せる。英語は rm_engine/audio/lang/en.json)。エディターの TrKey と同じ印。
constexpr const wchar_t* TrKey(const wchar_t* japanese) { return japanese; }
}  // namespace text

enum class EffectParamType : uint8_t {
    Number,  // min..max の数 (unit を付けて見せる)
    Choice,  // choices の番号 (0, 1, 2 …)
    Toggle,  // 0 / 1
    Bus,     // ほかのバス (保存は EffectValue::text のバスの id。計算には EffectContext のバスの番号、無い: -1)
};

struct EffectParam {
    std::string_view name;            // 保存する名前 (出荷したら変えない)
    const wchar_t* label = nullptr;   // text::TrKey
    const wchar_t* tooltip = nullptr; // text::TrKey (null: なし)
    EffectParamType type = EffectParamType::Number;
    float min = 0, max = 1, initial = 0, step = 0.01f;
    std::string_view unit;            // "dB" "Hz" "ms" "%" "s" "" (見せるだけ)
    bool logScale = false;            // つまみ・ドラッグを対数で (周波数)
    std::span<const wchar_t* const> choices;  // Choice: 見せる名前 (text::TrKey)
};

// 計算の外から読むもの。
struct EffectContext {
    // バス `bus` (番号) の、直前のブロックの大きさ (ピーク、倍率。無い番号: 0)。ダッキングの鍵。
    virtual float BusLevel(int bus) const = 0;

protected:
    ~EffectContext() = default;
};

class Effect {
public:
    virtual ~Effect() = default;
    virtual void Prepare(int sampleRate, int channels) = 0;
    virtual void Set(std::span<const float> values) = 0;
    virtual void Process(float* samples, int frames, const EffectContext& context) = 0;
    virtual void Reset() = 0;  // 尾・記憶を消す (止めた・飛ばしていた後)
    // 入力が無音になってから鳴り続ける長さ (秒。リバーブ・ディレイの尾)。0: すぐ無音。
    virtual double Tail() const { return 0; }
    // 外へ見せる値 (例: オートチューンの測った高さ)。`out` に入れた数を返す (無い: 0)。どのスレッドからでも呼べる
    // (効果は値を atomic で持つ)。ミキサーのパネルが Play 中に読む (MixGraph::Readout)。
    virtual int Readout(std::span<float> out) const {
        (void)out;
        return 0;
    }
};

struct EffectKind {
    std::string_view id;              // 例: "eq"
    const wchar_t* label = nullptr;   // text::TrKey
    const wchar_t* folder = nullptr;  // text::TrKey (「足す」メニューの分け方: 音色・響き・強さ … null: その他)
    std::span<const EffectParam> params;
    std::unique_ptr<Effect> (*create)() = nullptr;
    // Effect::Readout が出す値の数 (0: 見せない)。今は測った高さの並び (dsp/Pitch.h の AutotuneReadout) だけで、
    // ミキサーのパネルが欄の下に 1 行で見せる。
    int readouts = 0;
};

// RuntimeRegistry の口: 中身は EffectKind (static)。ほかのプラグインが効果の種類を足す。
inline constexpr char kAudioEffectPoint[] = "rm_engine.audio.effect";

// 組み込みの種類。段階 ①: "eq" "highpass" "lowpass" "reverb" "delay" "compressor" "limiter" "ducking"。
// 段階 ④ 色づけ: "chorus" "flanger" "phaser" "tremolo" "saturator" "overdrive" "distortion" "bitcrusher" "pan" "imager"。
// 段階 ⑤ 強さ: "gate" "expander" "deesser" "maximizer"。段階 ⑥ ピッチ: "pitchshift" "autotune"。
std::span<const EffectKind> BuiltinEffects();
// id の種類 (組み込みから。無い: null)。プラグインの種類はそれを差し出した RuntimeRegistry から探す (AudioEngine が持つ)。
const EffectKind* FindBuiltinEffect(std::string_view id);

// 効果の種類を id から探す (組み込み + プラグインが差し出したもの。無い: null)。
using EffectLookup = std::function<const EffectKind*(std::string_view id)>;
// 種類 `kind` の欄 `name` の初期値 (EffectParam::initial。無い種類・欄: 0)。
float EffectInitial(const EffectKind* kind, std::string_view name);

}  // namespace rm::audio
