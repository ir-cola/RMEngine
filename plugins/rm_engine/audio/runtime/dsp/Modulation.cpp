#include "rm_engine/audio/runtime/dsp/Modulation.h"

#include "rm_engine/audio/runtime/dsp/DspCommon.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace rm::audio::dsp {

namespace {

using text::TrKey;

constexpr EffectParam kRate(float min, float max, float initial) {
    return {.name = "rate", .label = TrKey(L"速さ (Hz)"), .tooltip = TrKey(L"1 秒に揺れる回数"),
            .min = min, .max = max, .initial = initial, .step = 0.01f, .unit = "Hz", .logScale = true};
}
constexpr EffectParam kSpread(float initial) {
    return {.name = "spread", .label = TrKey(L"左右の広がり (%)"), .tooltip = TrKey(L"左と右で揺れをずらして広げます (100% で半周ずれる)"),
            .min = 0, .max = 100, .initial = initial, .step = 1, .unit = "%"};
}
constexpr EffectParam kMix(float initial) {
    return {.name = "mix", .label = TrKey(L"効きの量 (%)"), .tooltip = TrKey(L"0% で元の音だけ、100% で揺らした音だけ"),
            .min = 0, .max = 100, .initial = initial, .step = 1, .unit = "%"};
}
constexpr EffectParam kFeedback(float initial) {
    return {.name = "feedback", .label = TrKey(L"くり返し (%)"), .tooltip = TrKey(L"揺らした音を入り口へ戻す強さ。大きいほど癖が強くなります (- は裏返して戻す)"),
            .min = -95, .max = 95, .initial = initial, .step = 1, .unit = "%"};
}

constexpr EffectParam kChorusParams[] = {
    kRate(0.05f, 5, 0.8f),
    {.name = "depth", .label = TrKey(L"揺れの深さ (ms)"), .tooltip = TrKey(L"遅れを揺らす幅。大きいほど音程が大きく揺れます"),
     .min = 0, .max = 10, .initial = 3, .step = 0.01f, .unit = "ms"},
    {.name = "delay", .label = TrKey(L"遅れ (ms)"), .tooltip = TrKey(L"元の音に重ねる音の遅れ (揺れの真ん中)"),
     .min = 5, .max = 40, .initial = 15, .step = 0.1f, .unit = "ms"},
    {.name = "voices", .label = TrKey(L"声の数"), .tooltip = TrKey(L"重ねる音の数。多いほど厚くなります"),
     .min = 1, .max = 4, .initial = 2, .step = 1},
    kSpread(100),
    kMix(50),
};
enum { kChRate, kChDepth, kChDelay, kChVoices, kChSpread, kChMix };

constexpr EffectParam kFlangerParams[] = {
    kRate(0.02f, 5, 0.25f),
    {.name = "depth", .label = TrKey(L"揺れの深さ (ms)"), .tooltip = TrKey(L"遅れを揺らす幅"),
     .min = 0, .max = 5, .initial = 2, .step = 0.01f, .unit = "ms"},
    {.name = "delay", .label = TrKey(L"遅れ (ms)"), .tooltip = TrKey(L"一番短いときの遅れ。ここから深さの分だけ長くなります"),
     .min = 0.1f, .max = 10, .initial = 1, .step = 0.01f, .unit = "ms", .logScale = true},
    kFeedback(50),
    kSpread(50),
    kMix(50),
};
enum { kFlRate, kFlDepth, kFlDelay, kFlFeedback, kFlSpread, kFlMix };

constexpr const wchar_t* kStageNames[] = {L"2", L"4", L"6", L"8", L"12"};
constexpr EffectParam kPhaserParams[] = {
    kRate(0.02f, 5, 0.5f),
    {.name = "stages", .label = TrKey(L"段の数"), .tooltip = TrKey(L"重ねるフィルターの数。多いほど溝が増えて癖が強くなります"),
     .type = EffectParamType::Choice, .min = 0, .max = 4, .initial = 1, .step = 1, .choices = kStageNames},
    {.name = "center", .label = TrKey(L"真ん中の周波数 (Hz)"), .tooltip = TrKey(L"溝が揺れる真ん中"),
     .min = 100, .max = 4000, .initial = 800, .step = 1, .unit = "Hz", .logScale = true},
    {.name = "depth", .label = TrKey(L"揺れの深さ (%)"), .tooltip = TrKey(L"100% で真ん中の周波数から上下 2 オクターブまで動かします"),
     .min = 0, .max = 100, .initial = 70, .step = 1, .unit = "%"},
    kFeedback(30),
    kSpread(50),
    kMix(50),
};
enum { kPhRate, kPhStages, kPhCenter, kPhDepth, kPhFeedback, kPhSpread, kPhMix };

constexpr const wchar_t* kShapeNames[] = {TrKey(L"サイン"), TrKey(L"三角"), TrKey(L"四角")};
constexpr EffectParam kTremoloParams[] = {
    kRate(0.1f, 20, 5),
    {.name = "depth", .label = TrKey(L"深さ (%)"), .tooltip = TrKey(L"音を下げる量。100% で一番下では 0 になります"),
     .min = 0, .max = 100, .initial = 50, .step = 1, .unit = "%"},
    {.name = "shape", .label = TrKey(L"波の形"), .tooltip = TrKey(L"サイン: なめらか / 三角: まっすぐ上り下り / 四角: 切り替わる (角は丸めます)"),
     .type = EffectParamType::Choice, .min = 0, .max = 2, .initial = 0, .step = 1, .choices = kShapeNames},
    {.name = "spread", .label = TrKey(L"左右のずれ (%)"), .tooltip = TrKey(L"100% で左右が交互に大きくなります (オートパン)"),
     .min = 0, .max = 100, .initial = 0, .step = 1, .unit = "%"},
};
enum { kTrRate, kTrDepth, kTrShape, kTrSpread };

constexpr int kBlock = 16;  // フェイザーの係数を作り直す間隔 (フレーム)

// 欄の読み書き (どの効果も同じ)。
template <size_t N>
class ParamEffect : public Effect {
public:
    explicit ParamEffect(std::span<const EffectParam> params) : params_(params) {
        for (size_t i = 0; i < N; ++i) target_[i] = params_[i].initial;
    }
    void Set(std::span<const float> values) override {
        for (size_t i = 0; i < N; ++i) target_[i] = ParamValue(values, params_, i);
        Targets();
        if (!primed_) Snap();
        primed_ = true;
    }

protected:
    virtual void Targets() = 0;  // target_ を Smoother の目標へ
    virtual void Snap() = 0;
    float T(int i) const { return target_[static_cast<size_t>(i)]; }
    // チャンネル c の波の位相のずれ (右 = 奇数のチャンネルを spread の分だけ。100% で半周)。
    static double ChannelOffset(int c, float spreadPercent) { return (c % 2) ? spreadPercent * 0.005 : 0.0; }

    std::span<const EffectParam> params_;
    std::array<float, N> target_{};
    Layout io_;
    double phase_ = 0;  // LFO (0..1)
    bool primed_ = false;
};

// チャンネルごとの遅延線 (コーラス・フランジャー)。
struct DelayLines {
    std::vector<float> data;
    int size = 0, newest = 0;

    void Prepare(int channels, int frames) {
        size = frames;
        data.assign(static_cast<size_t>(frames) * static_cast<size_t>(channels), 0.f);
        newest = 0;
    }
    void Clear() {
        std::fill(data.begin(), data.end(), 0.f);
        newest = 0;
    }
    float* Line(int c) { return data.data() + static_cast<size_t>(c) * static_cast<size_t>(size); }
    // 一番新しい所から delay サンプル前を読む (1 .. size - 3 に収める)。
    float Read(int c, float delay) { return ReadDelay(Line(c), size, newest, std::clamp(delay, 1.f, static_cast<float>(size - 3))); }
    void Advance() { newest = newest + 1 < size ? newest + 1 : 0; }
    void Write(int c, float x) { Line(c)[newest] = x; }
};

// ---- コーラス ----

class Chorus final : public ParamEffect<std::size(kChorusParams)> {
public:
    Chorus() : ParamEffect(kChorusParams) {
        Targets();
        Snap();
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        lines_.Prepare(io_.channels, static_cast<int>(std::ceil(0.06 * io_.sampleRate)) + 8);
        depth_.SetTime(io_.sampleRate, kSmoothMs);
        delay_.SetTime(io_.sampleRate, 30.0);  // 遅れはゆっくり (速いと音程が大きく揺れる)
        mix_.SetTime(io_.sampleRate, kSmoothMs);
        Targets();
        Snap();
        Reset();
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0 || lines_.data.empty()) return;
        const size_t count = io_.Count(frames);
        CleanInput(samples, count);
        const double step = T(kChRate) / io_.sampleRate;
        const int voices = std::clamp(static_cast<int>(std::lround(T(kChVoices))), 1, 4);
        const float voiceGain = 1.f / std::sqrt(static_cast<float>(voices));
        const float msToFrames = 0.001f * static_cast<float>(io_.sampleRate);
        for (int f = 0; f < frames; ++f) {
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            const float depth = depth_.Next() * msToFrames, center = delay_.Next() * msToFrames, mix = mix_.Next();
            lines_.Advance();
            for (int c = 0; c < io_.channels; ++c) {
                const float x = frame[c];
                lines_.Write(c, x);
                float wet = 0;
                for (int v = 0; v < voices; ++v) {
                    // 右は声と声の間の半分 (広がり 100% で) だけずらす。声の位相は 1/声の数 ずつなので、右を半周ずらすと
                    // 2 声では左と同じ並びになってしまう。
                    const double ph = phase_ + (static_cast<double>(v) + ChannelOffset(c, T(kChSpread))) / voices;
                    wet += lines_.Read(c, center + 0.5f * depth * LfoValue(LfoShape::Sine, ph));
                }
                frame[c] = x * (1.f - mix) + wet * voiceGain * mix;
            }
            phase_ += step;
            if (phase_ >= 1.0) phase_ -= 1.0;
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override { lines_.Clear(); }
    double Tail() const override { return 0.06; }

private:
    void Targets() override {
        depth_.SetTarget(T(kChDepth));
        delay_.SetTarget(T(kChDelay));
        mix_.SetTarget(T(kChMix) * 0.01f);
    }
    void Snap() override {
        depth_.Snap();
        delay_.Snap();
        mix_.Snap();
    }

    DelayLines lines_;
    Smoother depth_, delay_, mix_;
};

// ---- フランジャー ----

class Flanger final : public ParamEffect<std::size(kFlangerParams)> {
public:
    Flanger() : ParamEffect(kFlangerParams) {
        Targets();
        Snap();
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        lines_.Prepare(io_.channels, static_cast<int>(std::ceil(0.02 * io_.sampleRate)) + 8);
        depth_.SetTime(io_.sampleRate, kSmoothMs);
        delay_.SetTime(io_.sampleRate, 30.0);
        feedback_.SetTime(io_.sampleRate, kSmoothMs);
        mix_.SetTime(io_.sampleRate, kSmoothMs);
        Targets();
        Snap();
        Reset();
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0 || lines_.data.empty()) return;
        const size_t count = io_.Count(frames);
        CleanInput(samples, count);
        const double step = T(kFlRate) / io_.sampleRate;
        const float msToFrames = 0.001f * static_cast<float>(io_.sampleRate);
        for (int f = 0; f < frames; ++f) {
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            const float depth = depth_.Next() * msToFrames, base = delay_.Next() * msToFrames;
            const float fb = feedback_.Next(), mix = mix_.Next();
            for (int c = 0; c < io_.channels; ++c) {
                // 一番短い遅れ base から depth の分だけ長くなる (波は 0..1 に)。今の音より 1 つ前から読むので 1 引く。
                const float lfo = 0.5f + 0.5f * LfoValue(LfoShape::Sine, phase_ + ChannelOffset(c, T(kFlSpread)));
                const float y = lines_.Read(c, base + depth * lfo - 1.f);
                const float x = frame[c];
                feed_[static_cast<size_t>(c)] = Undenormal(x + y * fb);
                frame[c] = x * (1.f - mix) + y * mix;
            }
            lines_.Advance();
            for (int c = 0; c < io_.channels; ++c) lines_.Write(c, feed_[static_cast<size_t>(c)]);
            phase_ += step;
            if (phase_ >= 1.0) phase_ -= 1.0;
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override { lines_.Clear(); }

    double Tail() const override {
        const double d = (T(kFlDelay) + T(kFlDepth)) * 0.001, fb = std::abs(T(kFlFeedback)) * 0.01;
        if (fb < 0.001) return d;
        return d * (1.0 + std::log(0.001) / std::log(fb));
    }

private:
    void Targets() override {
        depth_.SetTarget(T(kFlDepth));
        delay_.SetTarget(T(kFlDelay));
        feedback_.SetTarget(T(kFlFeedback) * 0.01f);
        mix_.SetTarget(T(kFlMix) * 0.01f);
    }
    void Snap() override {
        depth_.Snap();
        delay_.Snap();
        feedback_.Snap();
        mix_.Snap();
    }

    DelayLines lines_;
    std::array<float, kMaxChannels> feed_{};
    Smoother depth_, delay_, feedback_, mix_;
};

// ---- フェイザー ----

class Phaser final : public ParamEffect<std::size(kPhaserParams)> {
public:
    static constexpr int kMaxStages = 12;

    Phaser() : ParamEffect(kPhaserParams) {
        Targets();
        Snap();
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        logCenter_.SetTime(io_.sampleRate, kSmoothMs, kBlock);
        depth_.SetTime(io_.sampleRate, kSmoothMs, kBlock);
        feedback_.SetTime(io_.sampleRate, kSmoothMs);
        mix_.SetTime(io_.sampleRate, kSmoothMs);
        Targets();
        Snap();
        Reset();
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0) return;
        const size_t count = io_.Count(frames);
        CleanInput(samples, count);
        const double step = T(kPhRate) / io_.sampleRate;
        const int stages = kPhaserStages[std::clamp(static_cast<int>(std::lround(T(kPhStages))), 0, static_cast<int>(std::size(kPhaserStages)) - 1)];
        const double nyquistGuard = 0.45 * io_.sampleRate;
        for (int f = 0; f < frames; ++f) {
            if ((counter_++ % kBlock) == 0) {
                // 溝の周波数 = 真ん中 × 2^(±2 オクターブ × 深さ × 波)。チャンネルごとに全域通過の係数を作り直す。
                const double center = std::exp(static_cast<double>(logCenter_.Next())), depth = depth_.Next();
                for (int c = 0; c < io_.channels; ++c) {
                    const double lfo = LfoValue(LfoShape::Sine, phase_ + ChannelOffset(c, T(kPhSpread)));
                    const double freq = std::clamp(center * std::exp2(2.0 * depth * lfo), 20.0, nyquistGuard);
                    const double t = std::tan(kPi * freq / io_.sampleRate);
                    coef_[static_cast<size_t>(c)] = static_cast<float>((t - 1.0) / (t + 1.0));
                }
            }
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            const float fb = feedback_.Next(), mix = mix_.Next();
            for (int c = 0; c < io_.channels; ++c) {
                const size_t ci = static_cast<size_t>(c);
                const float a = coef_[ci];
                const float x = frame[c];
                float s = x + last_[ci] * fb;
                float* st = state_[ci].data();
                for (int k = 0; k < stages; ++k) {
                    const float y = a * s + st[k];
                    st[k] = Undenormal(s - a * y);
                    s = y;
                }
                last_[ci] = Undenormal(s);
                frame[c] = x * (1.f - mix) + s * mix;
            }
            phase_ += step;
            if (phase_ >= 1.0) phase_ -= 1.0;
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override {
        for (auto& s : state_) s.fill(0.f);
        last_.fill(0.f);
        counter_ = 0;
    }

    double Tail() const override { return 0.05; }

private:
    void Targets() override {
        logCenter_.SetTarget(std::log(T(kPhCenter)));
        depth_.SetTarget(T(kPhDepth) * 0.01f);
        feedback_.SetTarget(T(kPhFeedback) * 0.01f);
        mix_.SetTarget(T(kPhMix) * 0.01f);
    }
    void Snap() override {
        logCenter_.Snap();
        depth_.Snap();
        feedback_.Snap();
        mix_.Snap();
    }

    std::array<std::array<float, kMaxStages>, kMaxChannels> state_{};
    std::array<float, kMaxChannels> coef_{}, last_{};
    Smoother logCenter_, depth_, feedback_, mix_;
    unsigned counter_ = 0;
};

// ---- トレモロ ----

class Tremolo final : public ParamEffect<std::size(kTremoloParams)> {
public:
    Tremolo() : ParamEffect(kTremoloParams) {
        Targets();
        Snap();
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        depth_.SetTime(io_.sampleRate, kSmoothMs);
        spread_.SetTime(io_.sampleRate, kSmoothMs);
        Targets();
        Snap();
        Reset();
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0) return;
        const size_t count = io_.Count(frames);
        CleanInput(samples, count);
        const double step = T(kTrRate) / io_.sampleRate;
        const LfoShape shape = static_cast<LfoShape>(std::clamp(static_cast<int>(std::lround(T(kTrShape))), 0, 2));
        for (int f = 0; f < frames; ++f) {
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            const float depth = depth_.Next(), spread = spread_.Next();
            for (int c = 0; c < io_.channels; ++c) {
                const float s = LfoValue(shape, phase_ + ChannelOffset(c, spread));
                frame[c] *= 1.f - depth * 0.5f * (1.f - s);  // 波の上で 1、下で 1 - 深さ
            }
            phase_ += step;
            if (phase_ >= 1.0) phase_ -= 1.0;
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override { phase_ = 0; }

private:
    void Targets() override {
        depth_.SetTarget(T(kTrDepth) * 0.01f);
        spread_.SetTarget(T(kTrSpread));
    }
    void Snap() override {
        depth_.Snap();
        spread_.Snap();
    }

    Smoother depth_, spread_;
};

}  // namespace

std::span<const EffectParam> ChorusParams() { return kChorusParams; }
std::span<const EffectParam> FlangerParams() { return kFlangerParams; }
std::span<const EffectParam> PhaserParams() { return kPhaserParams; }
std::span<const EffectParam> TremoloParams() { return kTremoloParams; }

std::unique_ptr<Effect> CreateChorus() { return std::make_unique<Chorus>(); }
std::unique_ptr<Effect> CreateFlanger() { return std::make_unique<Flanger>(); }
std::unique_ptr<Effect> CreatePhaser() { return std::make_unique<Phaser>(); }
std::unique_ptr<Effect> CreateTremolo() { return std::make_unique<Tremolo>(); }

}  // namespace rm::audio::dsp
