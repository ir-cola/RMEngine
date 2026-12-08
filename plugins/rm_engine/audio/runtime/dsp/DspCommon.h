#pragma once
// 音 - 効果の計算の共通の道具 (docs/AUDIO_MIXER.md 3 章)。純粋 (XAudio2・ファイル・画面を知らない)。
//
//   kMaxChannels     効果が計算するチャンネルの上限 (7.1 まで。それより多いチャンネルは素通し)
//   Smoother         値を目安の時間でなめらかに目標へ近づける (1 次の追従。急な変化で音がぷつっとしない)
//   ParamValue       Set に来た値の n 番目 (無い・NaN: 初期値。min..max に収める)
//   Undenormal       とても小さい数を 0 に (非正規化数は CPU がとても遅くなる。尾が消えていくところで出る)
//   CleanInput / CleanOutput  入ってきた NaN・inf を 0 に / 出す音に NaN・inf があれば黙らせる (外へは出さない)

#include "rm_engine/audio/runtime/Effect.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>

namespace rm::audio::dsp {

inline constexpr int kMaxChannels = 8;
inline constexpr double kPi = 3.14159265358979323846;
// 値の変化をなめらかにする 1 次の追従の時定数 (ms)。約 20 ms で 98% 近づく (Effect.h の「目安 20 ms」)。
inline constexpr double kSmoothMs = 5.0;

// 時間 `ms` で目標の約 63% まで近づく 1 次の追従の係数 (1 歩 = `stepFrames` フレーム)。0 ms: すぐ。
inline float FollowCoef(double sampleRate, double ms, int stepFrames = 1) {
    if (!(ms > 0) || !(sampleRate > 0)) return 0.f;
    return static_cast<float>(std::exp(-static_cast<double>(stepFrames) / (ms * 0.001 * sampleRate)));
}

inline float Undenormal(float x) { return std::abs(x) < 1e-15f ? 0.f : x; }
inline double Undenormal(double x) { return std::abs(x) < 1e-30 ? 0.0 : x; }

// 値をなめらかに目標へ。Snap で目標へ飛ぶ (最初の Set・Reset の後)。
class Smoother {
public:
    void SetTime(double sampleRate, double ms, int stepFrames = 1) { coef_ = FollowCoef(sampleRate, ms, stepFrames); }
    void SetTarget(float target) { target_ = target; }
    void Snap() { value_ = target_; }
    float Target() const { return target_; }
    float Value() const { return value_; }
    bool Settled() const { return value_ == target_; }
    // 1 歩進めて今の値を返す。目標のごく近くでは目標に止める (いつまでも計算し直さない)。
    float Next() {
        if (value_ != target_) {
            value_ = target_ + (value_ - target_) * coef_;
            if (std::abs(value_ - target_) <= 1e-6f * (1.f + std::abs(target_))) value_ = target_;
        }
        return value_;
    }

private:
    float value_ = 0, target_ = 0, coef_ = 0;
};

// Set の値の n 番目 (無い・NaN: その欄の初期値)。欄の範囲に収める。
inline float ParamValue(std::span<const float> values, std::span<const EffectParam> params, size_t n) {
    const EffectParam& p = params[n];
    float v = n < values.size() ? values[n] : p.initial;
    if (!std::isfinite(v)) v = p.initial;
    return std::clamp(v, std::min(p.min, p.max), std::max(p.min, p.max));
}

// 入ってきた音の NaN・inf を 0 に、とても大きな値を ±1000 (+60 dB) に (くり返しの中で inf に育てない)。
inline void CleanInput(float* samples, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        const float s = samples[i];
        if (!(std::abs(s) <= 1000.f)) samples[i] = std::isfinite(s) ? std::clamp(s, -1000.f, 1000.f) : 0.f;
    }
}

// 出す音に NaN・inf があれば、そのブロックを無音にして true (呼んだ効果は Reset して記憶を捨てる)。
inline bool CleanOutput(float* samples, size_t count) {
    bool bad = false;
    for (size_t i = 0; i < count; ++i) bad |= !std::isfinite(samples[i]);
    if (bad) std::fill(samples, samples + count, 0.f);
    return bad;
}

}  // namespace rm::audio::dsp
