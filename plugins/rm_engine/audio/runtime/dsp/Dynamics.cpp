#include "rm_engine/audio/runtime/dsp/Dynamics.h"

#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/audio/runtime/dsp/DspCommon.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace rm::audio::dsp {

namespace {

using text::TrKey;

constexpr EffectParam kCompressorParams[] = {
    {.name = "threshold", .label = TrKey(L"しきい値 (dB)"), .tooltip = TrKey(L"これより大きい音を縮めます"),
     .min = -60, .max = 0, .initial = -18, .step = 0.1f, .unit = "dB"},
    {.name = "ratio", .label = TrKey(L"比 (1:n)"), .tooltip = TrKey(L"しきい値を超えた分を 1/n に縮めます。4 なら 4 dB の超えが 1 dB に"),
     .min = 1, .max = 20, .initial = 4, .step = 0.1f, .logScale = true},
    {.name = "attack", .label = TrKey(L"立ち上がり (ms)"), .tooltip = TrKey(L"大きい音が来てから縮めるまでの速さ"),
     .min = 0.1f, .max = 200, .initial = 10, .step = 0.1f, .unit = "ms", .logScale = true},
    {.name = "release", .label = TrKey(L"戻り (ms)"), .tooltip = TrKey(L"音が小さくなってから元の大きさに戻るまでの速さ"),
     .min = 5, .max = 2000, .initial = 150, .step = 1, .unit = "ms", .logScale = true},
    {.name = "knee", .label = TrKey(L"ひざ (dB)"), .tooltip = TrKey(L"しきい値のまわりで、なめらかに縮め始める幅。0 でかっちり"),
     .min = 0, .max = 24, .initial = 6, .step = 0.1f, .unit = "dB"},
    {.name = "makeup", .label = TrKey(L"後で足す (dB)"), .tooltip = TrKey(L"縮めて小さくなった分を、全体に足して戻します"),
     .min = 0, .max = 24, .initial = 0, .step = 0.1f, .unit = "dB"},
};
enum { kThreshold, kRatio, kAttack, kRelease, kKnee, kMakeup };

constexpr EffectParam kLimiterParams[] = {
    {.name = "ceiling", .label = TrKey(L"上限 (dB)"), .tooltip = TrKey(L"音がこれを超えないようにします (5 ms 先を読んで、割れずに下げます)"),
     .min = -24, .max = 0, .initial = -1, .step = 0.1f, .unit = "dB"},
    {.name = "release", .label = TrKey(L"戻り (ms)"), .tooltip = TrKey(L"下げた後で元の大きさに戻るまでの速さ"),
     .min = 1, .max = 1000, .initial = 50, .step = 1, .unit = "ms", .logScale = true},
};
enum { kCeiling, kLimiterRelease };

constexpr EffectParam kDuckingParams[] = {
    {.name = "key", .label = TrKey(L"鍵のバス"), .tooltip = TrKey(L"このバスが鳴っている間、この音を下げます (例: 声のバスが鳴ると BGM を下げる)"),
     .type = EffectParamType::Bus, .min = -1, .max = 1024, .initial = -1, .step = 1},
    {.name = "depth", .label = TrKey(L"下げる量 (dB)"), .tooltip = TrKey(L"鍵のバスが鳴っている間に下げる大きさ"),
     .min = 0, .max = 60, .initial = 12, .step = 0.1f, .unit = "dB"},
    {.name = "threshold", .label = TrKey(L"しきい値 (dB)"), .tooltip = TrKey(L"鍵のバスがこれより大きいと下げます"),
     .min = -60, .max = 0, .initial = -30, .step = 0.1f, .unit = "dB"},
    {.name = "attack", .label = TrKey(L"立ち上がり (ms)"), .tooltip = TrKey(L"鍵のバスが鳴ってから下げきるまでの速さ"),
     .min = 1, .max = 1000, .initial = 30, .step = 1, .unit = "ms", .logScale = true},
    {.name = "release", .label = TrKey(L"戻り (ms)"), .tooltip = TrKey(L"鍵のバスが止んでから元の大きさに戻るまでの速さ"),
     .min = 10, .max = 5000, .initial = 400, .step = 1, .unit = "ms", .logScale = true},
};
enum { kKey, kDepth, kDuckThreshold, kDuckAttack, kDuckRelease };

// 下げる量 (dB、0 以下) を目標へ: 下げるときは立ち上がり、戻すときは戻りの速さで。
inline float FollowGain(float current, float target, float attackCoef, float releaseCoef) {
    const float coef = target < current ? attackCoef : releaseCoef;
    return target + (current - target) * coef;
}

struct Layout {
    int sampleRate = 48000, stride = 2, channels = 2;

    void Prepare(int sr, int ch) {
        sampleRate = sr > 0 ? sr : 48000;
        stride = std::max(1, ch);
        channels = std::min(stride, kMaxChannels);
    }
    float Peak(const float* frame) const {
        float p = 0;
        for (int c = 0; c < channels; ++c) p = std::max(p, std::abs(frame[c]));
        return p;
    }
};

// ---- コンプレッサー ----

class Compressor final : public Effect {
public:
    Compressor() {
        for (size_t i = 0; i < std::size(kCompressorParams); ++i) target_[i] = kCompressorParams[i].initial;
        Update();
        makeup_.Snap();
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        makeup_.SetTime(io_.sampleRate, kSmoothMs);
        Update();
        makeup_.Snap();
        Reset();
    }

    void Set(std::span<const float> values) override {
        for (size_t i = 0; i < std::size(kCompressorParams); ++i) target_[i] = ParamValue(values, kCompressorParams, i);
        Update();
        if (!primed_) makeup_.Snap();
        primed_ = true;
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0) return;
        const size_t count = static_cast<size_t>(frames) * static_cast<size_t>(io_.stride);
        CleanInput(samples, count);
        const float threshold = target_[kThreshold], ratio = target_[kRatio], knee = target_[kKnee];
        const float quiet = threshold - knee * 0.5f;  // これより小さい音は縮めない
        for (int f = 0; f < frames; ++f) {
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            const float inDb = GainToDb(io_.Peak(frame));
            const float want = inDb > quiet ? CompressorCurveDb(inDb, threshold, ratio, knee) - inDb : 0.f;
            reduction_ = std::min(0.f, FollowGain(reduction_, want, attack_, release_));
            const float makeup = makeup_.Next();
            if (reduction_ > -1e-4f && makeup == 0.f) continue;  // 縮めていない
            const float gain = DbToGain(reduction_ + makeup);
            for (int c = 0; c < io_.channels; ++c) frame[c] *= gain;
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override { reduction_ = 0; }

private:
    void Update() {
        attack_ = FollowCoef(io_.sampleRate, target_[kAttack]);
        release_ = FollowCoef(io_.sampleRate, target_[kRelease]);
        makeup_.SetTarget(target_[kMakeup]);
    }

    std::array<float, std::size(kCompressorParams)> target_{};
    Layout io_;
    Smoother makeup_;
    float attack_ = 0, release_ = 0, reduction_ = 0;
    bool primed_ = false;
};

// ---- リミッター ----

class Limiter final : public Effect {
public:
    Limiter() {
        for (size_t i = 0; i < std::size(kLimiterParams); ++i) target_[i] = kLimiterParams[i].initial;
        ceiling_.SetTarget(DbToGain(target_[kCeiling]));
        ceiling_.Snap();
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        lookahead_ = std::max(1, static_cast<int>(std::lround(kLimiterLookahead * io_.sampleRate)));
        delay_.assign(static_cast<size_t>(lookahead_) * static_cast<size_t>(io_.channels), 0.f);
        box_.assign(static_cast<size_t>(lookahead_), 1.f);
        minValue_.assign(static_cast<size_t>(lookahead_) + 1, 1.f);
        minIndex_.assign(static_cast<size_t>(lookahead_) + 1, 0);
        ceiling_.SetTime(io_.sampleRate, kSmoothMs);
        Update();
        ceiling_.Snap();
        Reset();
    }

    void Set(std::span<const float> values) override {
        for (size_t i = 0; i < std::size(kLimiterParams); ++i) target_[i] = ParamValue(values, kLimiterParams, i);
        Update();
        if (!primed_) ceiling_.Snap();
        primed_ = true;
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0 || delay_.empty()) return;
        const size_t count = static_cast<size_t>(frames) * static_cast<size_t>(io_.stride);
        CleanInput(samples, count);
        const int window = lookahead_ + 1;  // 今の音と、5 ms 先までの音
        for (int f = 0; f < frames; ++f) {
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            const float ceiling = ceiling_.Next();
            // 1. 今入った音が上限を超えないための倍率。
            const float peak = io_.Peak(frame);
            const float need = peak > ceiling ? ceiling / peak : 1.f;
            // 2. 窓の中の最小 (小さい順に並べた輪: 前から窓を出た物を捨て、後ろから今より大きい物を捨てて足す)。
            while (minCount_ > 0 && minIndex_[minHead_] + window <= time_) {
                minHead_ = (minHead_ + 1) % minValue_.size();
                --minCount_;
            }
            while (minCount_ > 0 && minValue_[Back()] >= need) --minCount_;
            const size_t slot = (minHead_ + static_cast<size_t>(minCount_)) % minValue_.size();
            minValue_[slot] = need;
            minIndex_[slot] = time_;
            ++minCount_;
            const float hold = minValue_[minHead_];
            // 3. 下げるのはすぐ、戻すのは戻りの速さで (戻るときも hold を超えない)。
            env_ = hold < env_ ? hold : hold + (env_ - hold) * release_;
            // 4. 5 ms の平均でなめらかに (平均は窓の最小より上にならない)。
            boxSum_ += static_cast<double>(env_) - box_[boxPos_];
            box_[boxPos_] = env_;
            if (++boxPos_ >= box_.size()) {
                boxPos_ = 0;
                boxSum_ = 0;  // 足し引きの誤差をためない
                for (const float v : box_) boxSum_ += v;
            }
            const float gain = std::min(1.f, static_cast<float>(boxSum_ / static_cast<double>(lookahead_)));
            // 5. 5 ms 前の音に掛ける。最後に上限で切る (丸めの誤差の分だけ。ふつうは触らない)。
            float* old = delay_.data() + delayPos_ * static_cast<size_t>(io_.channels);
            for (int c = 0; c < io_.channels; ++c) {
                const float x = frame[c];
                frame[c] = std::clamp(old[c] * gain, -ceiling, ceiling);
                old[c] = x;
            }
            if (++delayPos_ >= static_cast<size_t>(lookahead_)) delayPos_ = 0;
            ++time_;
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override {
        std::fill(delay_.begin(), delay_.end(), 0.f);
        std::fill(box_.begin(), box_.end(), 1.f);
        boxSum_ = static_cast<double>(box_.size());
        boxPos_ = delayPos_ = minHead_ = 0;
        minCount_ = 0;
        env_ = 1;
        time_ = 0;
    }

    double Tail() const override { return kLimiterLookahead; }

private:
    size_t Back() const { return (minHead_ + static_cast<size_t>(minCount_) - 1) % minValue_.size(); }

    void Update() {
        release_ = FollowCoef(io_.sampleRate, target_[kLimiterRelease]);
        ceiling_.SetTarget(DbToGain(target_[kCeiling]));
    }

    std::array<float, std::size(kLimiterParams)> target_{};
    Layout io_;
    Smoother ceiling_;  // 倍率
    std::vector<float> delay_;     // 5 ms 遅らせる音 (フレームの輪)
    std::vector<float> box_;       // 平均を取る倍率の輪
    std::vector<float> minValue_;  // 窓の最小の候補 (輪)
    std::vector<long long> minIndex_;
    double boxSum_ = 0;
    size_t boxPos_ = 0, delayPos_ = 0, minHead_ = 0;
    int minCount_ = 0, lookahead_ = 0;
    long long time_ = 0;
    float env_ = 1, release_ = 0;
    bool primed_ = false;
};

// ---- ダッキング ----

class Ducking final : public Effect {
public:
    Ducking() {
        for (size_t i = 0; i < std::size(kDuckingParams); ++i) target_[i] = kDuckingParams[i].initial;
        Update();
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        Update();
        Reset();
    }

    void Set(std::span<const float> values) override {
        for (size_t i = 0; i < std::size(kDuckingParams); ++i) target_[i] = ParamValue(values, kDuckingParams, i);
        Update();
    }

    void Process(float* samples, int frames, const EffectContext& context) override {
        if (!samples || frames <= 0) return;
        const size_t count = static_cast<size_t>(frames) * static_cast<size_t>(io_.stride);
        CleanInput(samples, count);
        const int key = static_cast<int>(std::lround(target_[kKey]));
        const float level = key >= 0 ? context.BusLevel(key) : 0.f;
        const float want = std::isfinite(level) && GainToDb(level) > target_[kDuckThreshold] ? -target_[kDepth] : 0.f;
        if (want == 0.f && reduction_ == 0.f) return;  // 下げていない
        for (int f = 0; f < frames; ++f) {
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            reduction_ = FollowGain(reduction_, want, attack_, release_);
            if (want == 0.f && reduction_ > -1e-4f) reduction_ = 0;
            const float gain = DbToGain(reduction_);
            for (int c = 0; c < io_.channels; ++c) frame[c] *= gain;
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override { reduction_ = 0; }

private:
    void Update() {
        attack_ = FollowCoef(io_.sampleRate, target_[kDuckAttack]);
        release_ = FollowCoef(io_.sampleRate, target_[kDuckRelease]);
    }

    std::array<float, std::size(kDuckingParams)> target_{};
    Layout io_;
    float attack_ = 0, release_ = 0, reduction_ = 0;
};

}  // namespace

float CompressorCurveDb(float inDb, float thresholdDb, float ratio, float kneeDb) {
    const float r = std::max(1.f, ratio);
    const float over = inDb - thresholdDb;
    if (kneeDb > 0 && std::abs(over) * 2.f <= kneeDb) {
        const float x = over + kneeDb * 0.5f;
        return inDb + (1.f / r - 1.f) * x * x / (2.f * kneeDb);
    }
    if (over <= 0) return inDb;
    return thresholdDb + over / r;
}

std::span<const EffectParam> CompressorParams() { return kCompressorParams; }
std::span<const EffectParam> LimiterParams() { return kLimiterParams; }
std::span<const EffectParam> DuckingParams() { return kDuckingParams; }

std::unique_ptr<Effect> CreateCompressor() { return std::make_unique<Compressor>(); }
std::unique_ptr<Effect> CreateLimiter() { return std::make_unique<Limiter>(); }
std::unique_ptr<Effect> CreateDucking() { return std::make_unique<Ducking>(); }

}  // namespace rm::audio::dsp
