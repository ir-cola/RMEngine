#include "rm_engine/audio/runtime/dsp/Delay.h"

#include "rm_engine/audio/runtime/dsp/DspCommon.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace rm::audio::dsp {

namespace {

using text::TrKey;

constexpr EffectParam kParams[] = {
    {.name = "time", .label = TrKey(L"遅れ (ms)"), .tooltip = TrKey(L"元の音からやまびこが返ってくるまでの時間"),
     .min = 1, .max = 2000, .initial = 350, .step = 1, .unit = "ms", .logScale = true},
    {.name = "feedback", .label = TrKey(L"くり返し (%)"), .tooltip = TrKey(L"やまびこが次のやまびこを生む強さ。大きいほど長く続きます"),
     .min = 0, .max = 95, .initial = 35, .step = 1, .unit = "%"},
    {.name = "mix", .label = TrKey(L"やまびこの量 (%)"), .tooltip = TrKey(L"0% で元の音だけ、100% でやまびこだけ"),
     .min = 0, .max = 100, .initial = 30, .step = 1, .unit = "%"},
    {.name = "damping", .label = TrKey(L"くり返しのこもり (%)"), .tooltip = TrKey(L"くり返すたびに高い音を弱めます (遠くのやまびこらしく)"),
     .min = 0, .max = 100, .initial = 20, .step = 1, .unit = "%"},
};
enum { kTime, kFeedback, kMix, kDamping };

constexpr double kMaxSeconds = 2.0;
constexpr double kTimeSmoothMs = 30.0;  // 遅れの長さは少しゆっくり変える (速いと音程が大きくゆれる)

class Delay final : public Effect {
public:
    Delay() {
        for (size_t i = 0; i < std::size(kParams); ++i) target_[i] = kParams[i].initial;
    }

    void Prepare(int sampleRate, int channels) override {
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
        stride_ = std::max(1, channels);
        channels_ = std::min(stride_, kMaxChannels);
        capacity_ = static_cast<int>(std::ceil(kMaxSeconds * sampleRate_)) + 4;
        buffer_.assign(static_cast<size_t>(capacity_) * static_cast<size_t>(channels_), 0.f);
        time_.SetTime(sampleRate_, kTimeSmoothMs);
        feedback_.SetTime(sampleRate_, kSmoothMs);
        mix_.SetTime(sampleRate_, kSmoothMs);
        damping_.SetTime(sampleRate_, kSmoothMs);
        ApplyTargets();
        SnapAll();
        Reset();
    }

    void Set(std::span<const float> values) override {
        for (size_t i = 0; i < std::size(kParams); ++i) target_[i] = ParamValue(values, kParams, i);
        ApplyTargets();
        if (!primed_) SnapAll();
        primed_ = true;
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0 || buffer_.empty()) return;
        const size_t count = static_cast<size_t>(frames) * static_cast<size_t>(stride_);
        CleanInput(samples, count);
        const float maxDelay = static_cast<float>(capacity_ - 2);
        for (int f = 0; f < frames; ++f) {
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(stride_);
            const float delay = std::clamp(time_.Next(), 1.f, maxDelay);
            const float fb = feedback_.Next();
            const float mix = mix_.Next();
            const float keep = damping_.Next() * 0.9f;  // 戻りのローパスの係数 (0: そのまま)
            // 読む所 (小数: 前後の 2 つをつなぐ)。
            double pos = static_cast<double>(write_) - delay;
            if (pos < 0) pos += capacity_;
            int i0 = static_cast<int>(pos);
            const float frac = static_cast<float>(pos - i0);
            if (i0 >= capacity_) i0 -= capacity_;
            const int i1 = i0 + 1 < capacity_ ? i0 + 1 : 0;
            for (int c = 0; c < channels_; ++c) {
                float* line = buffer_.data() + static_cast<size_t>(c) * static_cast<size_t>(capacity_);
                const float echo = line[i0] + (line[i1] - line[i0]) * frac;
                float& lp = lowpass_[c];
                lp = Undenormal(echo + (lp - echo) * keep);
                const float x = frame[c];
                line[write_] = Undenormal(x + lp * fb);
                frame[c] = x * (1.f - mix) + echo * mix;
            }
            if (++write_ >= capacity_) write_ = 0;
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override {
        std::fill(buffer_.begin(), buffer_.end(), 0.f);
        lowpass_.fill(0.f);
        write_ = 0;
    }

    double Tail() const override {
        const double t = target_[kTime] * 0.001, fb = target_[kFeedback] * 0.01;
        if (fb < 0.001) return t;
        return std::min(60.0, t * (1.0 + std::log(0.001) / std::log(fb)));  // 1/1000 (-60 dB) まで
    }

private:
    void ApplyTargets() {
        time_.SetTarget(target_[kTime] * 0.001f * static_cast<float>(sampleRate_));
        feedback_.SetTarget(target_[kFeedback] * 0.01f);
        mix_.SetTarget(target_[kMix] * 0.01f);
        damping_.SetTarget(target_[kDamping] * 0.01f);
    }

    void SnapAll() {
        time_.Snap();
        feedback_.Snap();
        mix_.Snap();
        damping_.Snap();
    }

    std::array<float, std::size(kParams)> target_{};
    std::vector<float> buffer_;  // チャンネルごとに capacity_ ずつ
    std::array<float, kMaxChannels> lowpass_{};
    Smoother time_, feedback_, mix_, damping_;
    int sampleRate_ = 48000, stride_ = 2, channels_ = 2, capacity_ = 0, write_ = 0;
    bool primed_ = false;
};

}  // namespace

std::span<const EffectParam> DelayParams() { return kParams; }
std::unique_ptr<Effect> CreateDelay() { return std::make_unique<Delay>(); }

}  // namespace rm::audio::dsp
