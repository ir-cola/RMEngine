#include "rm_engine/audio/runtime/dsp/Gate.h"

#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/audio/runtime/dsp/Biquad.h"
#include "rm_engine/audio/runtime/dsp/DspCommon.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace rm::audio::dsp {

namespace {

using text::TrKey;

constexpr EffectParam kKey = {.name = "key", .label = TrKey(L"鍵のバス"), .tooltip = TrKey(L"なし: 自分の音の大きさで開け閉めします。選ぶと、そのバスが鳴っている間だけ開きます"),
                              .type = EffectParamType::Bus, .min = -1, .max = 1024, .initial = -1, .step = 1};
constexpr EffectParam kRange(float initial, const wchar_t* tooltip) {
    return {.name = "range", .label = TrKey(L"下げる量 (dB)"), .tooltip = tooltip, .min = 0, .max = 90, .initial = initial, .step = 0.1f, .unit = "dB"};
}
constexpr EffectParam kAttack(float initial) {
    return {.name = "attack", .label = TrKey(L"開く速さ (ms)"), .tooltip = TrKey(L"音が来てから元の大きさに開くまでの速さ"),
            .min = 0.1f, .max = 100, .initial = initial, .step = 0.1f, .unit = "ms", .logScale = true};
}
constexpr EffectParam kRelease(float initial) {
    return {.name = "release", .label = TrKey(L"閉じる速さ (ms)"), .tooltip = TrKey(L"音が小さくなってから下げきるまでの速さ"),
            .min = 5, .max = 2000, .initial = initial, .step = 1, .unit = "ms", .logScale = true};
}

constexpr EffectParam kGateParams[] = {
    kKey,
    {.name = "threshold", .label = TrKey(L"しきい値 (dB)"), .tooltip = TrKey(L"これより大きいと開き、4 dB 下まで小さくなると閉じます"),
     .min = -90, .max = 0, .initial = -50, .step = 0.1f, .unit = "dB"},
    kRange(80, TrKey(L"閉じている間に下げる量。90 でほぼ無音")),
    kAttack(1),
    {.name = "hold", .label = TrKey(L"保つ時間 (ms)"), .tooltip = TrKey(L"小さくなってから閉じ始めるまで待つ時間 (音の切れ目でパタパタしない)"),
     .min = 0, .max = 1000, .initial = 50, .step = 1, .unit = "ms"},
    kRelease(100),
};
enum { kGKey, kGThreshold, kGRange, kGAttack, kGHold, kGRelease };

constexpr EffectParam kExpanderParams[] = {
    kKey,
    {.name = "threshold", .label = TrKey(L"しきい値 (dB)"), .tooltip = TrKey(L"これより小さい音を、さらに小さくします"),
     .min = -80, .max = 0, .initial = -40, .step = 0.1f, .unit = "dB"},
    {.name = "ratio", .label = TrKey(L"比 (1:n)"), .tooltip = TrKey(L"しきい値より 1 dB 下の音を n dB 下にします。2 なら 1 dB 下げる"),
     .min = 1, .max = 10, .initial = 2, .step = 0.1f, .logScale = true},
    kRange(40, TrKey(L"下げるのはここまで")),
    kAttack(5),
    kRelease(150),
};
enum { kEKey, kEThreshold, kERatio, kERange, kEAttack, kERelease };

constexpr EffectParam kDeesserParams[] = {
    {.name = "freq", .label = TrKey(L"周波数 (Hz)"), .tooltip = TrKey(L"これより高い音 (サ・シの音) の大きさを測って下げます"),
     .min = 2000, .max = 12000, .initial = 6000, .step = 1, .unit = "Hz", .logScale = true},
    {.name = "threshold", .label = TrKey(L"しきい値 (dB)"), .tooltip = TrKey(L"高い音がこれより大きいと下げます"),
     .min = -60, .max = 0, .initial = -30, .step = 0.1f, .unit = "dB"},
    kRange(8, TrKey(L"高い音を下げる量の上限")),
};
enum { kDFreq, kDThreshold, kDRange };

constexpr double kGateDetectMs = 10.0;     // 自分の音を測るピークが下がる時間
constexpr double kExpanderDetectMs = 20.0;
constexpr double kDeessAttackMs = 1.0, kDeessReleaseMs = 50.0;
constexpr float kDeessRatio = 4.f;
constexpr int kBlock = 16;

// ピークを測る: 大きい音にはすぐ、小さくなるときは時間 decay で下がる。
inline float FollowPeak(float env, float peak, float decayCoef) { return peak > env ? peak : peak + (env - peak) * decayCoef; }

// 下げる量 (dB、0 以下) を目標へ: 開く (上がる) ときは開く速さ、閉じる (下がる) ときは閉じる速さで。
inline float FollowOpen(float current, float target, float openCoef, float closeCoef) {
    return target + (current - target) * (target > current ? openCoef : closeCoef);
}

// 鍵の大きさ (dB): 鍵のバスがあればその直前のブロック、無ければ自分のピーク。
float KeyDb(float key, float ownPeak, const EffectContext& context) {
    const int bus = static_cast<int>(std::lround(key));
    const float level = bus >= 0 ? context.BusLevel(bus) : ownPeak;
    return std::isfinite(level) ? GainToDb(level) : -200.f;
}

// ---- ノイズゲート ----

class Gate final : public Effect {
public:
    Gate() {
        for (size_t i = 0; i < std::size(kGateParams); ++i) target_[i] = kGateParams[i].initial;
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        detect_ = FollowCoef(io_.sampleRate, kGateDetectMs);
        Reset();
    }

    void Set(std::span<const float> values) override {
        for (size_t i = 0; i < std::size(kGateParams); ++i) target_[i] = ParamValue(values, kGateParams, i);
    }

    void Process(float* samples, int frames, const EffectContext& context) override {
        if (!samples || frames <= 0) return;
        const size_t count = io_.Count(frames);
        CleanInput(samples, count);
        const float open = FollowCoef(io_.sampleRate, target_[kGAttack]), close = FollowCoef(io_.sampleRate, target_[kGRelease]);
        const float threshold = target_[kGThreshold], range = target_[kGRange];
        const int holdFrames = static_cast<int>(target_[kGHold] * 0.001f * static_cast<float>(io_.sampleRate));
        for (int f = 0; f < frames; ++f) {
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            env_ = FollowPeak(env_, io_.Peak(frame), detect_);
            const float level = KeyDb(target_[kGKey], env_, context);
            if (level > threshold) {
                open_ = true;
                held_ = 0;
            } else if (open_ && level < threshold - kGateHysteresisDb && ++held_ > holdFrames) {
                open_ = false;
            }
            gainDb_ = FollowOpen(gainDb_, open_ ? 0.f : -range, open, close);
            if (open_ && gainDb_ > -1e-4f) gainDb_ = 0.f;
            if (gainDb_ == 0.f) continue;
            const float gain = gainDb_ <= -90.f ? 0.f : DbToGain(gainDb_);
            for (int c = 0; c < io_.channels; ++c) frame[c] *= gain;
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override {
        env_ = 0;
        gainDb_ = 0;
        open_ = true;  // 始めは開いている (鳴り始めの音を欠かさない。小さければ閉じていく)
        held_ = 0;
    }

private:
    std::array<float, std::size(kGateParams)> target_{};
    Layout io_;
    float detect_ = 0, env_ = 0, gainDb_ = 0;
    int held_ = 0;
    bool open_ = true;
};

// ---- エキスパンダー ----

class Expander final : public Effect {
public:
    Expander() {
        for (size_t i = 0; i < std::size(kExpanderParams); ++i) target_[i] = kExpanderParams[i].initial;
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        detect_ = FollowCoef(io_.sampleRate, kExpanderDetectMs);
        Reset();
    }

    void Set(std::span<const float> values) override {
        for (size_t i = 0; i < std::size(kExpanderParams); ++i) target_[i] = ParamValue(values, kExpanderParams, i);
    }

    void Process(float* samples, int frames, const EffectContext& context) override {
        if (!samples || frames <= 0) return;
        const size_t count = io_.Count(frames);
        CleanInput(samples, count);
        const float open = FollowCoef(io_.sampleRate, target_[kEAttack]), close = FollowCoef(io_.sampleRate, target_[kERelease]);
        for (int f = 0; f < frames; ++f) {
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            env_ = FollowPeak(env_, io_.Peak(frame), detect_);
            const float level = KeyDb(target_[kEKey], env_, context);
            const float want = ExpanderReductionDb(level, target_[kEThreshold], target_[kERatio], target_[kERange]);
            gainDb_ = FollowOpen(gainDb_, want, open, close);
            if (want == 0.f && gainDb_ > -1e-4f) gainDb_ = 0.f;
            if (gainDb_ == 0.f) continue;
            const float gain = DbToGain(gainDb_);
            for (int c = 0; c < io_.channels; ++c) frame[c] *= gain;
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override {
        env_ = 0;
        gainDb_ = 0;
    }

private:
    std::array<float, std::size(kExpanderParams)> target_{};
    Layout io_;
    float detect_ = 0, env_ = 0, gainDb_ = 0;
};

// ---- ディエッサー ----

class Deesser final : public Effect {
public:
    Deesser() {
        for (size_t i = 0; i < std::size(kDeesserParams); ++i) target_[i] = kDeesserParams[i].initial;
        logFreq_.SetTarget(std::log(target_[kDFreq]));
        logFreq_.Snap();
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        attack_ = FollowCoef(io_.sampleRate, kDeessAttackMs);
        release_ = FollowCoef(io_.sampleRate, kDeessReleaseMs);
        logFreq_.SetTime(io_.sampleRate, kSmoothMs, kBlock);
        logFreq_.Snap();
        Reset();
    }

    void Set(std::span<const float> values) override {
        for (size_t i = 0; i < std::size(kDeesserParams); ++i) target_[i] = ParamValue(values, kDeesserParams, i);
        logFreq_.SetTarget(std::log(target_[kDFreq]));
        if (!primed_) logFreq_.Snap();
        primed_ = true;
        dirty_ = true;
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0) return;
        const size_t count = io_.Count(frames);
        CleanInput(samples, count);
        const float threshold = target_[kDThreshold], range = target_[kDRange];
        for (int f = 0; f < frames; ++f) {
            if ((counter_++ % kBlock) == 0) {
                // 測るハイパスと、下げる高い棚の係数 (周波数・下げる量が動いたときだけ作り直す)。
                const bool moving = !logFreq_.Settled();
                const float logFreq = logFreq_.Next();
                if (moving || dirty_) detect_ = MakeHighpass(std::exp(static_cast<double>(logFreq)), 0.7071, io_.sampleRate);
                if (moving || dirty_ || reduction_ != madeFor_) {
                    shelf_ = MakeHighShelf(std::exp(static_cast<double>(logFreq)), reduction_, io_.sampleRate);
                    madeFor_ = reduction_;
                }
                dirty_ = false;
            }
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            float peak = 0;
            for (int c = 0; c < io_.channels; ++c) {
                const size_t ci = static_cast<size_t>(c);
                peak = std::max(peak, std::abs(detectState_[ci].Process(detect_, frame[c])));
                frame[c] = shelfState_[ci].Process(shelf_, frame[c]);
            }
            env_ = peak > env_ ? peak + (env_ - peak) * attack_ : peak + (env_ - peak) * release_;
            const float over = GainToDb(env_) - threshold;
            reduction_ = over > 0 ? -std::min(range, over * (1.f - 1.f / kDeessRatio)) : 0.f;
        }
        for (BiquadState& s : detectState_) s.Flush();
        for (BiquadState& s : shelfState_) s.Flush();
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override {
        detectState_.fill({});
        shelfState_.fill({});
        env_ = 0;
        reduction_ = madeFor_ = 0;
        counter_ = 0;
        dirty_ = true;
    }

private:
    std::array<float, std::size(kDeesserParams)> target_{};
    Layout io_;
    Smoother logFreq_;
    BiquadCoefs detect_, shelf_;  // 測るハイパス・下げる高い棚 (下げる量 0 dB の棚はそのまま通す)
    std::array<BiquadState, kMaxChannels> detectState_{}, shelfState_{};
    float attack_ = 0, release_ = 0, env_ = 0, reduction_ = 0, madeFor_ = 0;
    unsigned counter_ = 0;
    bool primed_ = false, dirty_ = true;
};

}  // namespace

float ExpanderReductionDb(float inDb, float thresholdDb, float ratio, float rangeDb) {
    const float under = thresholdDb - inDb;
    if (!(under > 0)) return 0.f;
    return -std::min(std::max(0.f, rangeDb), under * (std::max(1.f, ratio) - 1.f));
}

std::span<const EffectParam> GateParams() { return kGateParams; }
std::span<const EffectParam> ExpanderParams() { return kExpanderParams; }
std::span<const EffectParam> DeesserParams() { return kDeesserParams; }

std::unique_ptr<Effect> CreateGate() { return std::make_unique<Gate>(); }
std::unique_ptr<Effect> CreateExpander() { return std::make_unique<Expander>(); }
std::unique_ptr<Effect> CreateDeesser() { return std::make_unique<Deesser>(); }

}  // namespace rm::audio::dsp
