#include "rm_engine/audio/runtime/dsp/Distortion.h"

#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/audio/runtime/dsp/Biquad.h"
#include "rm_engine/audio/runtime/dsp/DspCommon.h"
#include "rm_engine/audio/runtime/dsp/Oversample.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace rm::audio::dsp {

namespace {

using text::TrKey;

constexpr EffectParam kOutput(float min, float initial) {
    return {.name = "output", .label = TrKey(L"出す大きさ (dB)"), .tooltip = TrKey(L"歪ませると音が大きくなるので、ここで下げてそろえます"),
            .min = min, .max = 12, .initial = initial, .step = 0.1f, .unit = "dB"};
}
constexpr EffectParam kMix = {.name = "mix", .label = TrKey(L"効きの量 (%)"), .tooltip = TrKey(L"0% で元の音だけ、100% で歪ませた音だけ"),
                              .min = 0, .max = 100, .initial = 100, .step = 1, .unit = "%"};
constexpr EffectParam kTone(float max, float initial) {
    return {.name = "tone", .label = TrKey(L"音色 (Hz)"), .tooltip = TrKey(L"歪ませた後に、これより高い音を弱めます (低いほど丸い音)"),
            .min = 500, .max = max, .initial = initial, .step = 1, .unit = "Hz", .logScale = true};
}
constexpr EffectParam kDrive(float max, float initial) {
    return {.name = "drive", .label = TrKey(L"強さ (dB)"), .tooltip = TrKey(L"曲線へ入れる前に上げる量。大きいほど強く歪みます"),
            .min = 0, .max = max, .initial = initial, .step = 0.1f, .unit = "dB"};
}

constexpr EffectParam kSaturatorParams[] = {
    kDrive(24, 6),
    {.name = "warmth", .label = TrKey(L"温かさ (%)"), .tooltip = TrKey(L"上下を非対称に曲げて、偶数の倍音 (やわらかい響き) を足します"),
     .min = 0, .max = 100, .initial = 0, .step = 1, .unit = "%"},
    kOutput(-24, 0),
    kMix,
};

constexpr EffectParam kOverdriveParams[] = {kDrive(40, 18), kTone(12000, 4000), kOutput(-40, -6), kMix};

constexpr const wchar_t* kDistortionTypes[] = {TrKey(L"切る"), TrKey(L"ファズ"), TrKey(L"折り返し (フォールド)")};
constexpr EffectParam kDistortionParams[] = {
    {.name = "type", .label = TrKey(L"型"), .tooltip = TrKey(L"切る: 大きい所をかっちり切る / ファズ: 片側を強く切ってジリジリ / 折り返し: 大きい所が折れて戻り、金属的に"),
     .type = EffectParamType::Choice, .min = 0, .max = 2, .initial = 0, .step = 1, .choices = kDistortionTypes},
    kDrive(48, 24),
    kTone(16000, 6000),
    kOutput(-48, -12),
    kMix,
};

constexpr EffectParam kBitcrusherParams[] = {
    {.name = "bits", .label = TrKey(L"ビット数"), .tooltip = TrKey(L"音の大きさを何段で表すか。少ないほど段々の、昔のゲーム機のような音"),
     .min = 1, .max = 16, .initial = 8, .step = 1},
    {.name = "rate", .label = TrKey(L"サンプルレート (Hz)"), .tooltip = TrKey(L"この間隔でしか値を取り直しません。低いほどザラザラ (元のレート以上で変わりません)"),
     .min = 200, .max = 48000, .initial = 11025, .step = 1, .unit = "Hz", .logScale = true},
    kMix,
};

constexpr int kBlock = 16;  // 音色のフィルターの係数を作り直す間隔 (フレーム)

// 3 つの歪みの欄の番号 (-1: その欄は無い)。
struct DriveDef {
    std::span<const EffectParam> params;
    DriveCurve curve;
    int type, drive, warmth, tone, output, mix;
    double preHighpassHz;  // 0: 切らない
};

const DriveDef kSaturatorDef{kSaturatorParams, DriveCurve::Saturate, -1, 0, 1, -1, 2, 3, 0};
const DriveDef kOverdriveDef{kOverdriveParams, DriveCurve::Overdrive, -1, 0, -1, 1, 2, 3, 80};
const DriveDef kDistortionDef{kDistortionParams, DriveCurve::Clip, 0, 1, -1, 2, 3, 4, 0};

class DriveEffect final : public Effect {
public:
    explicit DriveEffect(const DriveDef& def) : def_(def) {
        for (size_t i = 0; i < def_.params.size(); ++i) target_[i] = def_.params[i].initial;
        ApplyTargets();
        SnapAll();
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        drive_.SetTime(io_.sampleRate, kSmoothMs);
        warmth_.SetTime(io_.sampleRate, kSmoothMs);
        output_.SetTime(io_.sampleRate, kSmoothMs);
        mix_.SetTime(io_.sampleRate, kSmoothMs);
        logTone_.SetTime(io_.sampleRate, kSmoothMs, kBlock);
        oversampler_.Prepare(io_.channels);
        dry_.assign(static_cast<size_t>(Oversampler4::kLatency) * static_cast<size_t>(io_.channels), 0.f);
        for (int c = 0; c < kMaxChannels; ++c) {
            dc_[static_cast<size_t>(c)].Prepare(io_.sampleRate);
            pre_[static_cast<size_t>(c)].Prepare(io_.sampleRate, def_.preHighpassHz > 0 ? def_.preHighpassHz : 10.0);
        }
        ApplyTargets();
        SnapAll();
        Reset();
    }

    void Set(std::span<const float> values) override {
        for (size_t i = 0; i < def_.params.size(); ++i) target_[i] = ParamValue(values, def_.params, i);
        ApplyTargets();
        if (!primed_) SnapAll();
        primed_ = true;
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0 || dry_.empty()) return;
        const size_t count = io_.Count(frames);
        CleanInput(samples, count);
        const DriveCurve curve = def_.type >= 0 ? static_cast<DriveCurve>(static_cast<int>(DriveCurve::Clip) + static_cast<int>(target_[static_cast<size_t>(def_.type)]))
                                                : def_.curve;
        const bool pre = def_.preHighpassHz > 0;
        std::array<float, kOversample> up{};
        for (int f = 0; f < frames; ++f) {
            if (def_.tone >= 0 && (counter_++ % kBlock) == 0) {
                const float logTone = logTone_.Next();
                tone_ = MakeLowpass(std::exp(static_cast<double>(logTone)), 0.7071, io_.sampleRate);
            }
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            const float drive = drive_.Next(), bias = warmth_.Next() * 0.5f, output = output_.Next(), mix = mix_.Next();
            float* dry = dry_.data() + static_cast<size_t>(dryPos_) * static_cast<size_t>(io_.channels);
            for (int c = 0; c < io_.channels; ++c) {
                const size_t ci = static_cast<size_t>(c);
                const float x = frame[c];
                const float in = pre ? pre_[ci].Process(x) : x;
                oversampler_.Up(c, in * drive, up.data());
                for (float& u : up) u = DriveShape(curve, u, bias);
                float y = dc_[ci].Process(oversampler_.Down(c, up.data()));
                if (def_.tone >= 0) y = toneState_[ci].Process(tone_, y);
                // 元の音は 4 倍の計算と同じだけ遅らせて混ぜる。
                const float late = dry[c];
                dry[c] = x;
                frame[c] = late * (1.f - mix) + y * output * mix;
            }
            if (++dryPos_ >= Oversampler4::kLatency) dryPos_ = 0;
        }
        for (BiquadState& s : toneState_) s.Flush();
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override {
        oversampler_.Reset();
        std::fill(dry_.begin(), dry_.end(), 0.f);
        for (DcBlocker& d : dc_) d.Reset();
        for (DcBlocker& d : pre_) d.Reset();
        toneState_.fill({});
        dryPos_ = 0;
        counter_ = 0;
    }

    double Tail() const override { return static_cast<double>(Oversampler4::kLatency) / io_.sampleRate + 0.01; }

private:
    float At(int index, float fallback) const { return index >= 0 ? target_[static_cast<size_t>(index)] : fallback; }

    void ApplyTargets() {
        drive_.SetTarget(DbToGain(At(def_.drive, 0)));
        warmth_.SetTarget(At(def_.warmth, 0) * 0.01f);
        output_.SetTarget(DbToGain(At(def_.output, 0)));
        mix_.SetTarget(At(def_.mix, 100) * 0.01f);
        logTone_.SetTarget(std::log(std::max(1.f, At(def_.tone, 20000))));
    }

    void SnapAll() {
        drive_.Snap();
        warmth_.Snap();
        output_.Snap();
        mix_.Snap();
        logTone_.Snap();
        if (def_.tone >= 0) tone_ = MakeLowpass(std::exp(static_cast<double>(logTone_.Value())), 0.7071, io_.sampleRate);
    }

    const DriveDef& def_;
    std::array<float, 8> target_{};
    Layout io_;
    Smoother drive_, warmth_, output_, mix_, logTone_;
    Oversampler4 oversampler_;
    std::vector<float> dry_;  // 遅らせる元の音 (32 フレームの輪)
    std::array<DcBlocker, kMaxChannels> dc_{}, pre_{};
    std::array<BiquadState, kMaxChannels> toneState_{};
    BiquadCoefs tone_;
    int dryPos_ = 0;
    unsigned counter_ = 0;
    bool primed_ = false;
};

// ---- ビットクラッシャー ----

class Bitcrusher final : public Effect {
public:
    Bitcrusher() {
        for (size_t i = 0; i < std::size(kBitcrusherParams); ++i) target_[i] = kBitcrusherParams[i].initial;
        mix_.SetTarget(target_[2] * 0.01f);
        mix_.Snap();
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        mix_.SetTime(io_.sampleRate, kSmoothMs);
        mix_.Snap();
        Reset();
    }

    void Set(std::span<const float> values) override {
        for (size_t i = 0; i < std::size(kBitcrusherParams); ++i) target_[i] = ParamValue(values, kBitcrusherParams, i);
        mix_.SetTarget(target_[2] * 0.01f);
        if (!primed_) mix_.Snap();
        primed_ = true;
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0) return;
        const size_t count = io_.Count(frames);
        CleanInput(samples, count);
        const float levels = std::exp2(std::round(target_[0]) - 1.f);  // 片側の段の数 (8 ビット: 128)
        const double step = std::min(1.0, static_cast<double>(target_[1]) / io_.sampleRate);
        for (int f = 0; f < frames; ++f) {
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            phase_ += step;
            const bool take = phase_ >= 1.0;
            if (take) phase_ -= 1.0;
            const float mix = mix_.Next();
            for (int c = 0; c < io_.channels; ++c) {
                const size_t ci = static_cast<size_t>(c);
                if (take) held_[ci] = std::clamp(std::round(frame[c] * levels) / levels, -1.f, 1.f);
                frame[c] = frame[c] * (1.f - mix) + held_[ci] * mix;
            }
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override {
        held_.fill(0.f);
        phase_ = 1.0;  // 次のフレームで取る
    }

private:
    std::array<float, std::size(kBitcrusherParams)> target_{};
    Layout io_;
    Smoother mix_;
    std::array<float, kMaxChannels> held_{};
    double phase_ = 1.0;
    bool primed_ = false;
};

}  // namespace

float DriveShape(DriveCurve curve, float x, float bias) {
    switch (curve) {
        case DriveCurve::Saturate: return std::tanh(x + bias) - std::tanh(bias);
        case DriveCurve::Overdrive: return x >= 0 ? std::tanh(x) : std::tanh(0.6f * x) / 0.6f;  // 下側はゆるく曲がる
        case DriveCurve::Clip: return std::clamp(x, -1.f, 1.f);
        case DriveCurve::Fuzz: return std::clamp(x + 0.2f, -1.f, 0.6f) - 0.2f;  // 上側を早く切る (後で直流を取る)
        case DriveCurve::Fold: return std::sin(static_cast<float>(kPi) * 0.5f * x);
    }
    return x;
}

std::span<const EffectParam> SaturatorParams() { return kSaturatorParams; }
std::span<const EffectParam> OverdriveParams() { return kOverdriveParams; }
std::span<const EffectParam> DistortionParams() { return kDistortionParams; }
std::span<const EffectParam> BitcrusherParams() { return kBitcrusherParams; }

std::unique_ptr<Effect> CreateSaturator() { return std::make_unique<DriveEffect>(kSaturatorDef); }
std::unique_ptr<Effect> CreateOverdrive() { return std::make_unique<DriveEffect>(kOverdriveDef); }
std::unique_ptr<Effect> CreateDistortion() { return std::make_unique<DriveEffect>(kDistortionDef); }
std::unique_ptr<Effect> CreateBitcrusher() { return std::make_unique<Bitcrusher>(); }

}  // namespace rm::audio::dsp
