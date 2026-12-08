#include "rm_engine/audio/runtime/dsp/Filters.h"

#include "rm_engine/audio/runtime/dsp/Biquad.h"
#include "rm_engine/audio/runtime/dsp/DspCommon.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace rm::audio::dsp {

namespace {

using text::TrKey;

constexpr EffectParam kEqParams[] = {
    {.name = "lowFreq", .label = TrKey(L"低い音の周波数"), .tooltip = TrKey(L"これより低い音をまとめて上げ下げします (棚)"),
     .min = 20, .max = 1000, .initial = 200, .step = 1, .unit = "Hz", .logScale = true},
    {.name = "lowGain", .label = TrKey(L"低い音 (dB)"), .tooltip = TrKey(L"低い音を上げる (+) か下げる (-) 量"),
     .min = -24, .max = 24, .initial = 0, .step = 0.1f, .unit = "dB"},
    {.name = "midFreq", .label = TrKey(L"中の音の周波数"), .tooltip = TrKey(L"この周波数のまわりを山の形に上げ下げします"),
     .min = 100, .max = 10000, .initial = 1000, .step = 1, .unit = "Hz", .logScale = true},
    {.name = "midGain", .label = TrKey(L"中の音 (dB)"), .tooltip = TrKey(L"中の音を上げる (+) か下げる (-) 量"),
     .min = -24, .max = 24, .initial = 0, .step = 0.1f, .unit = "dB"},
    {.name = "midQ", .label = TrKey(L"中の音の幅 (Q)"), .tooltip = TrKey(L"大きいほど狭い範囲だけを変えます"),
     .min = 0.1f, .max = 10, .initial = 1, .step = 0.01f, .logScale = true},
    {.name = "highFreq", .label = TrKey(L"高い音の周波数"), .tooltip = TrKey(L"これより高い音をまとめて上げ下げします (棚)"),
     .min = 1000, .max = 20000, .initial = 5000, .step = 1, .unit = "Hz", .logScale = true},
    {.name = "highGain", .label = TrKey(L"高い音 (dB)"), .tooltip = TrKey(L"高い音を上げる (+) か下げる (-) 量"),
     .min = -24, .max = 24, .initial = 0, .step = 0.1f, .unit = "dB"},
};

constexpr EffectParam kHighpassParams[] = {
    {.name = "freq", .label = TrKey(L"周波数"), .tooltip = TrKey(L"これより低い音を切ります"),
     .min = 20, .max = 20000, .initial = 80, .step = 1, .unit = "Hz", .logScale = true},
    {.name = "q", .label = TrKey(L"鋭さ (Q)"), .tooltip = TrKey(L"0.71 で平ら。大きいと周波数の近くが盛り上がります"),
     .min = 0.1f, .max = 10, .initial = 0.7071f, .step = 0.01f, .logScale = true},
};

constexpr EffectParam kLowpassParams[] = {
    {.name = "freq", .label = TrKey(L"周波数"), .tooltip = TrKey(L"これより高い音を切ります"),
     .min = 20, .max = 20000, .initial = 8000, .step = 1, .unit = "Hz", .logScale = true},
    {.name = "q", .label = TrKey(L"鋭さ (Q)"), .tooltip = TrKey(L"0.71 で平ら。大きいと周波数の近くが盛り上がります"),
     .min = 0.1f, .max = 10, .initial = 0.7071f, .step = 0.01f, .logScale = true},
};

enum class Shape { LowShelf, Peak, HighShelf, Lowpass, Highpass };

// 1 つのフィルターと、それが読む欄の番号 (-1: 使わない)。
struct BandDef {
    Shape shape;
    int freq, gain, q;
};

constexpr BandDef kEqBands[] = {{Shape::LowShelf, 0, 1, -1}, {Shape::Peak, 2, 3, 4}, {Shape::HighShelf, 5, 6, -1}};
constexpr BandDef kHighpassBands[] = {{Shape::Highpass, 0, -1, 1}};
constexpr BandDef kLowpassBands[] = {{Shape::Lowpass, 0, -1, 1}};

constexpr int kMaxBands = 3;
constexpr int kBlock = 16;  // 値を近づけて係数を作り直す間隔 (フレーム)

class FilterEffect final : public Effect {
public:
    FilterEffect(std::span<const EffectParam> params, std::span<const BandDef> bands) : params_(params), bands_(bands) {
        std::array<float, 8> initial{};
        for (size_t i = 0; i < params.size() && i < initial.size(); ++i) initial[i] = params[i].initial;
        SetTargets(std::span<const float>(initial.data(), params.size()));
        SnapAll();
    }

    void Prepare(int sampleRate, int channels) override {
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
        stride_ = std::max(1, channels);
        channels_ = std::min(stride_, kMaxChannels);
        for (Band& b : band_) {
            b.logFreq.SetTime(sampleRate_, kSmoothMs, kBlock);
            b.gain.SetTime(sampleRate_, kSmoothMs, kBlock);
            b.q.SetTime(sampleRate_, kSmoothMs, kBlock);
        }
        SnapAll();
        Reset();
    }

    void Set(std::span<const float> values) override {
        SetTargets(values);
        if (!primed_) SnapAll();  // 最初の値はすぐ (初期値から近づけない)
        primed_ = true;
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0) return;
        const size_t count = static_cast<size_t>(frames) * static_cast<size_t>(stride_);
        CleanInput(samples, count);
        for (int start = 0; start < frames; start += kBlock) {
            Step();
            const int end = std::min(frames, start + kBlock);
            for (int f = start; f < end; ++f) {
                float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(stride_);
                for (int c = 0; c < channels_; ++c) {
                    float x = frame[c];
                    for (size_t b = 0; b < bands_.size(); ++b) x = band_[b].state[c].Process(band_[b].coefs, x);
                    frame[c] = x;
                }
            }
        }
        for (size_t b = 0; b < bands_.size(); ++b)
            for (int c = 0; c < channels_; ++c) band_[b].state[c].Flush();
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override {
        for (Band& b : band_)
            for (BiquadState& s : b.state) s = {};
    }

private:
    struct Band {
        Smoother logFreq, gain, q;  // 周波数は log2 で近づける (耳の感じ方に合う)
        BiquadCoefs coefs;
        std::array<BiquadState, kMaxChannels> state{};
    };

    void SetTargets(std::span<const float> values) {
        for (size_t i = 0; i < bands_.size(); ++i) {
            const BandDef& d = bands_[i];
            Band& b = band_[i];
            b.logFreq.SetTarget(std::log2(ParamValue(values, params_, static_cast<size_t>(d.freq))));
            b.gain.SetTarget(d.gain >= 0 ? ParamValue(values, params_, static_cast<size_t>(d.gain)) : 0.f);
            b.q.SetTarget(d.q >= 0 ? ParamValue(values, params_, static_cast<size_t>(d.q)) : 0.7071f);
        }
    }

    void SnapAll() {
        for (size_t i = 0; i < bands_.size(); ++i) {
            band_[i].logFreq.Snap();
            band_[i].gain.Snap();
            band_[i].q.Snap();
            MakeCoefs(i);
        }
    }

    // 値を 1 歩近づけ、動いた帯だけ係数を作り直す。
    void Step() {
        for (size_t i = 0; i < bands_.size(); ++i) {
            Band& b = band_[i];
            if (b.logFreq.Settled() && b.gain.Settled() && b.q.Settled()) continue;
            b.logFreq.Next();
            b.gain.Next();
            b.q.Next();
            MakeCoefs(i);
        }
    }

    void MakeCoefs(size_t i) {
        Band& b = band_[i];
        const double f = std::exp2(static_cast<double>(b.logFreq.Value()));
        const double g = b.gain.Value(), q = b.q.Value(), sr = sampleRate_;
        switch (bands_[i].shape) {
            case Shape::LowShelf: b.coefs = MakeLowShelf(f, g, sr); break;
            case Shape::Peak: b.coefs = MakePeak(f, q, g, sr); break;
            case Shape::HighShelf: b.coefs = MakeHighShelf(f, g, sr); break;
            case Shape::Lowpass: b.coefs = MakeLowpass(f, q, sr); break;
            case Shape::Highpass: b.coefs = MakeHighpass(f, q, sr); break;
        }
    }

    std::span<const EffectParam> params_;
    std::span<const BandDef> bands_;
    std::array<Band, kMaxBands> band_{};
    int sampleRate_ = 48000, stride_ = 2, channels_ = 2;
    bool primed_ = false;
};

}  // namespace

std::span<const EffectParam> EqParams() { return kEqParams; }
std::span<const EffectParam> HighpassParams() { return kHighpassParams; }
std::span<const EffectParam> LowpassParams() { return kLowpassParams; }

std::unique_ptr<Effect> CreateEq() { return std::make_unique<FilterEffect>(kEqParams, kEqBands); }
std::unique_ptr<Effect> CreateHighpass() { return std::make_unique<FilterEffect>(kHighpassParams, kHighpassBands); }
std::unique_ptr<Effect> CreateLowpass() { return std::make_unique<FilterEffect>(kLowpassParams, kLowpassBands); }

}  // namespace rm::audio::dsp
