#pragma once
// 音 - 音の高さの効果 (docs/AUDIO_MIXER.md 12 章。段階 ⑥ ピッチ): ピッチシフター・オートチューン。
//
//   pitchshift  速さはそのままで高さだけを変える。位相ボコーダー: 窓を掛けた塊 (1024 / 2048 サンプル、4 分の 1 ずつ
//               ずらす) を FFT で周波数ごとに分け、塊の間の位相の進みから各成分の本当の周波数を出し、
//               山 (ピーク) のまわりをまとめて比の分だけずらし (位相ロック)、位相を積み上げて戻し、重ねて足す。
//               遅れは塊の長さ (2048 なら 48 kHz で 43 ms)。元の音も同じだけ遅らせて混ぜる
//   autotune    声の高さを測り (YIN)、選んだ音階の一番近い音へ直す。直し方は TD-PSOLA: 測った周期ごとに
//               2 周期分の波を窓で切り出し、直した周期の間隔で並べ直して重ねる (波の形 = 声の特徴 (フォルマント)
//               はそのままで高さだけ変わる)。声でない音 (周期が無い) は同じ間隔で並べ直すだけ (そのまま)
//
// オートチューンは測った高さを外へ見せる (Effect::Readout: 測った音 (MIDI の番号、小数)・直す先の音・声か)。

#include "rm_engine/audio/runtime/Effect.h"

#include <cmath>
#include <memory>
#include <span>
#include <string>

namespace rm::audio::dsp {

std::span<const EffectParam> PitchShiftParams();  // semitones cents quality mix
std::span<const EffectParam> AutotuneParams();    // key scale speed amount

std::unique_ptr<Effect> CreatePitchShift();
std::unique_ptr<Effect> CreateAutotune();

// ---- オートチューンの純粋な所 (テストが見る) ----

// 音階 (選ぶ欄の番号の順)。
enum class Scale : int { Chromatic, Major, Minor, MajorPentatonic, MinorPentatonic };
// 音階の 12 音のうち使う音 (キーを 0 として半音の数: 例 メジャー = 0 2 4 5 7 9 11) か。
bool InScale(Scale scale, int semitoneFromKey);
// MIDI の番号 (小数。69 = A4 = 440 Hz) に一番近い、キー `key` (0 = C … 11 = B) の音階の音 (整数の MIDI の番号)。
int NearestNote(float midi, int key, Scale scale);
inline float MidiOfHz(float hz) { return 69.f + 12.f * std::log2(hz / 440.f); }
inline float HzOfMidi(float midi) { return 440.f * std::exp2((midi - 69.f) / 12.f); }
// 音の名前 (例: 69 → "A4"、61 → "C#4")。
std::string NoteName(int midi);

// YIN で周期を測る: `x` (長さ window + maxLag + 1) の、周期 (サンプル、小数。見つからない: 0) と、確からしさ
// (正規化した差の最小。小さいほど確か)。lag は minLag..maxLag。`scratch` は maxLag + 2 個以上 (計算の置き場)。
struct PitchEstimate {
    float period = 0, aperiodicity = 1;
};
PitchEstimate EstimatePeriod(const float* x, int window, int minLag, int maxLag, std::span<float> scratch, float threshold = 0.15f);

// オートチューンが見せる値の並び (Effect::Readout の番号)。
enum AutotuneReadout : int { kReadVoiced, kReadMidi, kReadTarget, kReadCount };

}  // namespace rm::audio::dsp
