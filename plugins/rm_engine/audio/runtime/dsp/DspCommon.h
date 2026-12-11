#pragma once
// 音 - 効果の計算の共通の道具 (docs/AUDIO_MIXER.md 3 章)。純粋 (XAudio2・ファイル・画面を知らない)。
//
//   kMaxChannels     効果が計算するチャンネルの上限 (7.1 まで。それより多いチャンネルは素通し)
//   Smoother         値を目安の時間でなめらかに目標へ近づける (1 次の追従。急な変化で音がぷつっとしない)
//   ParamValue       Set に来た値の n 番目 (無い・NaN: 初期値。min..max に収める)
//   Undenormal       とても小さい数を 0 に (非正規化数は CPU がとても遅くなる。尾が消えていくところで出る)
//   CleanInput / CleanOutput  入ってきた NaN・inf を 0 に / 出す音に NaN・inf があれば黙らせる (外へは出さない)
//   Layout           Prepare に来たサンプルレートとチャンネルの形
//   LfoValue         揺らす効果のゆっくりした波 (サイン・三角・四角)
//   ReadDelay        遅延線を小数の位置で読む (エルミート補間)
//   DcBlocker        直流を取る (歪みの片寄り)

#include "rm_engine/audio/runtime/Effect.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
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

// Prepare に来た形: サンプルレート・1 フレームの float の数 (stride)・計算するチャンネルの数 (kMaxChannels まで)。
struct Layout {
    int sampleRate = 48000, stride = 2, channels = 2;

    void Prepare(int sr, int ch) {
        sampleRate = sr > 0 ? sr : 48000;
        stride = std::max(1, ch);
        channels = std::min(stride, kMaxChannels);
    }
    size_t Count(int frames) const { return static_cast<size_t>(frames) * static_cast<size_t>(stride); }
    float Peak(const float* frame) const {
        float p = 0;
        for (int c = 0; c < channels; ++c) p = std::max(p, std::abs(frame[c]));
        return p;
    }
};

// 揺らす効果のゆっくりした波 (LFO)。位相は 0..1 (1 周)。
enum class LfoShape : uint8_t { Sine, Triangle, Square };
// 位相 `phase` (0..1) の波の値 (-1..1)。四角は角を丸めた物 (ぷつっと鳴らない)。
inline float LfoValue(LfoShape shape, double phase) {
    phase -= std::floor(phase);
    switch (shape) {
        case LfoShape::Triangle: return static_cast<float>(phase < 0.5 ? 4.0 * phase - 1.0 : 3.0 - 4.0 * phase);
        case LfoShape::Square: return static_cast<float>(std::tanh(6.0 * std::sin(2.0 * kPi * phase)) / std::tanh(6.0));
        case LfoShape::Sine:
        default: return static_cast<float>(std::sin(2.0 * kPi * phase));
    }
}

// 遅延線を小数の位置で読む (4 点のエルミート補間。直線より高い音がこもらない)。`line` は長さ `size` の輪、
// `newest` は一番新しく書いた所、`delay` はそこから何サンプル前か (1 以上、size - 3 以下)。
inline float ReadDelay(const float* line, int size, int newest, float delay) {
    const int whole = static_cast<int>(delay);
    const float t = delay - static_cast<float>(whole);
    auto at = [&](int back) {
        int i = newest - back;
        while (i < 0) i += size;
        return line[i];
    };
    // 新しい方から y0 (back = whole - 1) … y3 (whole + 2)。t が 0 なら y1 そのもの。
    const float y0 = at(whole - 1), y1 = at(whole), y2 = at(whole + 1), y3 = at(whole + 2);
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + y1;
}

// 直流 (0 Hz のずれ) を取る 1 次のハイパス (既定 10 Hz)。歪みで上下が非対称になったときの片寄りを消す。
// 周波数を変えれば、低い音を少し切る 1 次のハイパスにもなる。
struct DcBlocker {
    float x1 = 0, y1 = 0, r = 0.9987f;
    void Prepare(int sampleRate, double hz = 10.0) { r = static_cast<float>(std::exp(-2.0 * kPi * hz / std::max(1000, sampleRate))); }
    float Process(float x) {
        const float y = x - x1 + r * y1;
        x1 = x;
        y1 = Undenormal(y);
        return y1;
    }
    void Reset() { x1 = y1 = 0; }
};

}  // namespace rm::audio::dsp
