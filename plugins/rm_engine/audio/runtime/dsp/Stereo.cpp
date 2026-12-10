#include "rm_engine/audio/runtime/dsp/Stereo.h"

#include "rm_engine/audio/runtime/dsp/Biquad.h"
#include "rm_engine/audio/runtime/dsp/DspCommon.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace rm::audio::dsp {

namespace {

using text::TrKey;

constexpr EffectParam kPanParams[] = {
    {.name = "pan", .label = TrKey(L"位置 (左 - / 右 +)"), .tooltip = TrKey(L"-100 で左だけ、100 で右だけ。真ん中では左右そのまま (反対側を下げ、寄せた側を少し上げます)"),
     .min = -100, .max = 100, .initial = 0, .step = 1},
};

constexpr EffectParam kImagerParams[] = {
    {.name = "width", .label = TrKey(L"広がり (%)"), .tooltip = TrKey(L"0% でモノラル (真ん中だけ)、100% でそのまま、200% で左右の差が 2 倍"),
     .min = 0, .max = 200, .initial = 100, .step = 1, .unit = "%"},
    {.name = "monoBelow", .label = TrKey(L"これより低い音は真ん中 (Hz)"), .tooltip = TrKey(L"この周波数より低い音を真ん中に集めます (低い音がふらつかない)。0 でしない"),
     .min = 0, .max = 500, .initial = 0, .step = 1, .unit = "Hz"},
};

constexpr int kBlock = 16;
constexpr double kOffHz = 10.0;  // 「しない」(0) のときの周波数 (聞こえない低さ。0 との行き来もなめらかに動かすため)

// ---- パン ----

class Pan final : public Effect {
public:
    Pan() {
        target_ = kPanParams[0].initial;
        position_.SetTarget(target_ * 0.01f);
        position_.Snap();
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        position_.SetTime(io_.sampleRate, kSmoothMs);
        position_.Snap();
    }

    void Set(std::span<const float> values) override {
        target_ = ParamValue(values, kPanParams, 0);
        position_.SetTarget(target_ * 0.01f);
        if (!primed_) position_.Snap();
        primed_ = true;
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0) return;
        const size_t count = io_.Count(frames);
        CleanInput(samples, count);  // (1 チャンネルでも NaN は通さない)
        if (io_.channels < 2) return;
        if (position_.Settled() && position_.Value() == 0.f) return;  // 真ん中: そのまま
        for (int f = 0; f < frames; ++f) {
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            const PanGains g = BalanceGains(position_.Next());
            frame[0] *= g.left;
            frame[1] *= g.right;
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override {}

private:
    float target_ = 0;
    Layout io_;
    Smoother position_;
    bool primed_ = false;
};

// ---- ステレオイメージャー ----

class Imager final : public Effect {
public:
    Imager() {
        for (size_t i = 0; i < std::size(kImagerParams); ++i) target_[i] = kImagerParams[i].initial;
        Targets();
        SnapAll();
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        width_.SetTime(io_.sampleRate, kSmoothMs);
        logFreq_.SetTime(io_.sampleRate, kSmoothMs, kBlock);
        Targets();
        SnapAll();
        Reset();
    }

    void Set(std::span<const float> values) override {
        for (size_t i = 0; i < std::size(kImagerParams); ++i) target_[i] = ParamValue(values, kImagerParams, i);
        Targets();
        if (!primed_) SnapAll();
        primed_ = true;
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0) return;
        const size_t count = io_.Count(frames);
        CleanInput(samples, count);  // (1 チャンネルでも NaN は通さない)
        if (io_.channels < 2) return;
        for (int f = 0; f < frames; ++f) {
            if (!logFreq_.Settled() && (counter_++ % kBlock) == 0) MakeCoefs(logFreq_.Next());
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            const float width = width_.Next();
            const float mid = 0.5f * (frame[0] + frame[1]);
            float side = 0.5f * (frame[0] - frame[1]);
            side = hp_[1].Process(coefs_, hp_[0].Process(coefs_, side));
            side *= width;
            frame[0] = mid + side;
            frame[1] = mid - side;
        }
        hp_[0].Flush();
        hp_[1].Flush();
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override {
        hp_ = {};
        counter_ = 0;
    }

private:
    void Targets() {
        width_.SetTarget(target_[0] * 0.01f);
        logFreq_.SetTarget(static_cast<float>(std::log(std::max(kOffHz, static_cast<double>(target_[1])))));
    }
    void SnapAll() {
        width_.Snap();
        logFreq_.Snap();
        MakeCoefs(logFreq_.Value());
    }
    void MakeCoefs(float logFreq) { coefs_ = MakeHighpass(std::exp(static_cast<double>(logFreq)), 0.7071, io_.sampleRate); }

    std::array<float, std::size(kImagerParams)> target_{};
    Layout io_;
    Smoother width_, logFreq_;
    BiquadCoefs coefs_;
    std::array<BiquadState, 2> hp_{};  // 2 つ重ねて 4 次 (リンクウィッツ・ライリー)
    unsigned counter_ = 0;
    bool primed_ = false;
};

}  // namespace

PanGains BalanceGains(float position) {
    const float p = std::clamp(position, -1.f, 1.f);
    const float theta = (p + 1.f) * static_cast<float>(kPi) * 0.25f;
    constexpr float kRoot2 = 1.41421356f;
    return {kRoot2 * std::cos(theta), kRoot2 * std::sin(theta)};
}

std::span<const EffectParam> PanParams() { return kPanParams; }
std::span<const EffectParam> ImagerParams() { return kImagerParams; }

std::unique_ptr<Effect> CreatePan() { return std::make_unique<Pan>(); }
std::unique_ptr<Effect> CreateImager() { return std::make_unique<Imager>(); }

}  // namespace rm::audio::dsp
