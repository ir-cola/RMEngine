#include "rm_engine/audio/runtime/dsp/Reverb.h"

#include "rm_engine/audio/runtime/dsp/DspCommon.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace rm::audio::dsp {

namespace {

using text::TrKey;

constexpr const wchar_t* kTypeNames[] = {TrKey(L"部屋"), TrKey(L"ホール"), TrKey(L"洞窟"), TrKey(L"板")};

constexpr EffectParam kParams[] = {
    {.name = "type", .label = TrKey(L"響きの型"), .tooltip = TrKey(L"部屋: 短く自然・ホール: 長く広い・洞窟: 粗く遠い・板: 濃く明るい (昔の鉄板の響き)"),
     .type = EffectParamType::Choice, .min = 0, .max = 3, .initial = 0, .step = 1, .choices = kTypeNames},
    {.name = "size", .label = TrKey(L"広さ (%)"), .tooltip = TrKey(L"大きいほど壁が遠く、響きの粒の間が空きます"),
     .min = 0, .max = 100, .initial = 50, .step = 1, .unit = "%"},
    {.name = "decay", .label = TrKey(L"残る長さ (s)"), .tooltip = TrKey(L"響きが 60 dB 小さくなるまでの秒数"),
     .min = 0.1f, .max = 20, .initial = 1.5f, .step = 0.01f, .unit = "s", .logScale = true},
    {.name = "damping", .label = TrKey(L"こもり (%)"), .tooltip = TrKey(L"大きいほど高い音が早く消えます (柔らかい壁)"),
     .min = 0, .max = 100, .initial = 50, .step = 1, .unit = "%"},
    {.name = "predelay", .label = TrKey(L"始まりの遅れ (ms)"), .tooltip = TrKey(L"元の音から響きが始まるまでの時間 (広い所ほど長い)"),
     .min = 0, .max = 200, .initial = 10, .step = 1, .unit = "ms"},
    {.name = "mix", .label = TrKey(L"響きの量 (%)"), .tooltip = TrKey(L"0% で元の音だけ、100% で響きだけ"),
     .min = 0, .max = 100, .initial = 30, .step = 1, .unit = "%"},
};
enum { kType, kSize, kDecay, kDamping, kPredelay, kMix };

// Freeverb の長さ (44.1 kHz のサンプル数)。互いに割り切れない数にして、響きの粒が重ならないようにする。
constexpr int kCombBase[] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
constexpr int kAllpassBase[] = {556, 441, 341, 225};
constexpr int kStereoSpread = 23;  // 右の遅れを長くする分
constexpr int kCombs = 8, kAllpasses = 4;

// 型ごとの違い。
struct TypeDef {
    float combScale;     // くし形の長さの倍率 (壁までの遠さ)
    float allpassScale;  // 全域通過の長さの倍率
    float allpassGain;   // 散らす強さ (大きいほど粒が細かく濃い)
    float dampScale;     // こもりの効き
};
constexpr TypeDef kTypes[] = {
    {1.0f, 1.0f, 0.5f, 1.0f},  // 部屋
    {1.6f, 1.4f, 0.6f, 1.0f},  // ホール
    {2.4f, 0.8f, 0.3f, 1.2f},  // 洞窟
    {0.6f, 0.7f, 0.7f, 0.4f},  // 板
};
constexpr float kMaxTypeScale = 2.4f, kMaxAllpassScale = 1.4f;
constexpr float kMinSizeScale = 0.5f, kMaxSizeScale = 1.5f;
constexpr float kMaxPredelayMs = 200.f;
constexpr float kInputGain = 0.03f, kWetGain = 3.0f;  // Freeverb と同じ大きさのつり合い
constexpr int kBlock = 32;                             // 戻りの量を作り直す間隔 (フレーム)

// 大きな 1 本の配列の中の遅延線 (長さ length の輪。読む所 = 書く所 = length 前に書いた音)。
struct Line {
    size_t offset = 0;
    int capacity = 1, length = 1, index = 0;
};

class Reverb final : public Effect {
public:
    Reverb() {
        for (size_t i = 0; i < std::size(kParams); ++i) target_[i] = kParams[i].initial;
    }

    void Prepare(int sampleRate, int channels) override {
        sampleRate_ = sampleRate > 0 ? sampleRate : 48000;
        stride_ = std::max(1, channels);
        channels_ = std::min(stride_, kMaxChannels);
        const double rate = sampleRate_ / 44100.0;
        size_t total = 0;
        auto place = [&](Line& l, double maxLength) {
            l.capacity = std::max(1, static_cast<int>(std::ceil(maxLength)) + 2);
            l.offset = total;
            total += static_cast<size_t>(l.capacity);
        };
        for (int side = 0; side < 2; ++side) {
            for (int i = 0; i < kCombs; ++i) place(comb_[side][i], (kCombBase[i] + kStereoSpread) * kMaxTypeScale * kMaxSizeScale * rate);
            for (int i = 0; i < kAllpasses; ++i) place(allpass_[side][i], (kAllpassBase[i] + kStereoSpread) * kMaxAllpassScale * kMaxSizeScale * rate);
        }
        place(predelay_, kMaxPredelayMs * 0.001 * sampleRate_);
        buffer_.assign(total, 0.f);  // 計算の中ではメモリを取らない
        mix_.SetTime(sampleRate_, kSmoothMs);
        decay_.SetTime(sampleRate_, kSmoothMs, kBlock);
        damping_.SetTime(sampleRate_, kSmoothMs, kBlock);
        ApplyTargets();
        mix_.Snap();
        decay_.Snap();
        damping_.Snap();
        UpdateLengths();
        UpdateFeedback();
        Reset();
    }

    void Set(std::span<const float> values) override {
        for (size_t i = 0; i < std::size(kParams); ++i) target_[i] = ParamValue(values, kParams, i);
        ApplyTargets();
        if (!primed_) {
            mix_.Snap();
            decay_.Snap();
            damping_.Snap();
            UpdateFeedback();
        }
        primed_ = true;
        UpdateLengths();
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0 || buffer_.empty()) return;
        const size_t count = static_cast<size_t>(frames) * static_cast<size_t>(stride_);
        CleanInput(samples, count);
        float* buf = buffer_.data();
        const float inScale = kInputGain / static_cast<float>(channels_);
        for (int start = 0; start < frames; start += kBlock) {
            if (!decay_.Settled() || !damping_.Settled()) {
                decay_.Next();
                damping_.Next();
                UpdateFeedback();
            }
            const int end = std::min(frames, start + kBlock);
            for (int f = start; f < end; ++f) {
                float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(stride_);
                float in = 0;
                for (int c = 0; c < channels_; ++c) in += frame[c];
                in = DelayLine(buf, predelay_, in * inScale);
                float wet[2];
                for (int side = 0; side < 2; ++side) {
                    float acc = 0;
                    for (int i = 0; i < kCombs; ++i) acc += Comb(buf, side, i, in);
                    for (int i = 0; i < kAllpasses; ++i) acc = Allpass(buf, allpass_[side][i], acc);
                    wet[side] = acc * kWetGain;
                }
                const float mix = mix_.Next();
                const float dry = 1.f - mix;
                if (channels_ == 1) {
                    frame[0] = frame[0] * dry + 0.5f * (wet[0] + wet[1]) * mix;
                } else {
                    for (int c = 0; c < channels_; ++c) frame[c] = frame[c] * dry + wet[c & 1] * mix;
                }
            }
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override {
        std::fill(buffer_.begin(), buffer_.end(), 0.f);
        for (auto& side : combStore_) side.fill(0.f);
        for (auto& side : comb_)
            for (Line& l : side) l.index = 0;
        for (auto& side : allpass_)
            for (Line& l : side) l.index = 0;
        predelay_.index = 0;
    }

    double Tail() const override { return target_[kPredelay] * 0.001 + target_[kDecay] + 0.1; }

private:
    void ApplyTargets() {
        mix_.SetTarget(target_[kMix] * 0.01f);
        decay_.SetTarget(target_[kDecay]);
        damping_.SetTarget(target_[kDamping] * 0.01f);
    }

    const TypeDef& Type() const { return kTypes[std::clamp(static_cast<int>(std::lround(target_[kType])), 0, 3)]; }

    // 型・広さ・始まりの遅れから遅延線の長さを決める (変わるとその場で長さが変わる: 動かしながらだと少し音が飛ぶ)。
    void UpdateLengths() {
        if (buffer_.empty()) return;
        const TypeDef& t = Type();
        const double size = kMinSizeScale + (kMaxSizeScale - kMinSizeScale) * target_[kSize] * 0.01;
        const double rate = sampleRate_ / 44100.0;
        auto setLength = [](Line& l, double length) {
            l.length = std::clamp(static_cast<int>(std::lround(length)), 1, l.capacity);
            if (l.index >= l.length) l.index = 0;
        };
        for (int side = 0; side < 2; ++side) {
            const int spread = side * kStereoSpread;
            for (int i = 0; i < kCombs; ++i) setLength(comb_[side][i], (kCombBase[i] + spread) * t.combScale * size * rate);
            for (int i = 0; i < kAllpasses; ++i) setLength(allpass_[side][i], (kAllpassBase[i] + spread) * t.allpassScale * size * rate);
        }
        setLength(predelay_, std::max(1.0, target_[kPredelay] * 0.001 * sampleRate_));
        allpassGain_ = t.allpassGain;
        UpdateFeedback();
    }

    // くし形の戻りの量: 長さ L の線を 1 周するたびに g 倍 → RT60 秒で 1/1000 (-60 dB) になる g = 10^(-3 L / (RT60 · rate))。
    void UpdateFeedback() {
        const double rt60 = std::max(0.05, static_cast<double>(decay_.Value())) * sampleRate_;
        for (int side = 0; side < 2; ++side)
            for (int i = 0; i < kCombs; ++i)
                feedback_[side][i] = static_cast<float>(std::pow(10.0, -3.0 * comb_[side][i].length / rt60));
        damp_ = std::clamp(damping_.Value() * 0.4f * Type().dampScale, 0.f, 0.95f);
    }

    static float DelayLine(float* buf, Line& l, float in) {
        float* line = buf + l.offset;
        const float out = line[l.index];
        line[l.index] = in;
        if (++l.index >= l.length) l.index = 0;
        return out;
    }

    float Comb(float* buf, int side, int i, float in) {
        Line& l = comb_[side][i];
        float* line = buf + l.offset;
        const float out = line[l.index];
        float& store = combStore_[side][i];
        store = Undenormal(out * (1.f - damp_) + store * damp_);  // 戻りの中のローパス (こもり)
        line[l.index] = Undenormal(in + store * feedback_[side][i]);
        if (++l.index >= l.length) l.index = 0;
        return out;
    }

    float Allpass(float* buf, Line& l, float in) const {
        float* line = buf + l.offset;
        const float delayed = line[l.index];
        line[l.index] = Undenormal(in + delayed * allpassGain_);
        if (++l.index >= l.length) l.index = 0;
        return delayed - in;
    }

    std::array<float, std::size(kParams)> target_{};
    std::vector<float> buffer_;
    std::array<std::array<Line, kCombs>, 2> comb_{};
    std::array<std::array<Line, kAllpasses>, 2> allpass_{};
    std::array<std::array<float, kCombs>, 2> combStore_{};
    std::array<std::array<float, kCombs>, 2> feedback_{};
    Line predelay_;
    Smoother mix_, decay_, damping_;
    float damp_ = 0.2f, allpassGain_ = 0.5f;
    int sampleRate_ = 48000, stride_ = 2, channels_ = 2;
    bool primed_ = false;
};

}  // namespace

std::span<const EffectParam> ReverbParams() { return kParams; }
std::unique_ptr<Effect> CreateReverb() { return std::make_unique<Reverb>(); }

}  // namespace rm::audio::dsp
