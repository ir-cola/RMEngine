#include "rm_engine/audio/runtime/dsp/Pitch.h"

#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/audio/runtime/dsp/DspCommon.h"
#include "rm_engine/audio/runtime/dsp/Fft.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <vector>

namespace rm::audio::dsp {

namespace {

using text::TrKey;

constexpr const wchar_t* kQualityNames[] = {TrKey(L"速さ (遅れ 約 21 ms)"), TrKey(L"質 (遅れ 約 43 ms)")};
constexpr int kQualitySizes[] = {1024, 2048};  // 48 kHz のときの塊の長さ (ほかのレートでは同じ時間になる 2 の累乗)
constexpr int kOverlap = 4;                     // 塊を 4 分の 1 ずつずらす

constexpr EffectParam kPitchShiftParams[] = {
    {.name = "semitones", .label = TrKey(L"高さ (半音)"), .tooltip = TrKey(L"上げる (+) か下げる (-) 半音の数。12 で 1 オクターブ"),
     .min = -24, .max = 24, .initial = 0, .step = 1},
    {.name = "cents", .label = TrKey(L"細かい高さ (セント)"), .tooltip = TrKey(L"半音の 100 分の 1 の単位で足します"),
     .min = -100, .max = 100, .initial = 0, .step = 1},
    {.name = "quality", .label = TrKey(L"質"), .tooltip = TrKey(L"速さ: 遅れが短い / 質: 低い音や和音がきれい (遅れが長い)"),
     .type = EffectParamType::Choice, .min = 0, .max = 1, .initial = 1, .step = 1, .choices = kQualityNames},
    {.name = "mix", .label = TrKey(L"効きの量 (%)"), .tooltip = TrKey(L"0% で元の音だけ、100% で高さを変えた音だけ"),
     .min = 0, .max = 100, .initial = 100, .step = 1, .unit = "%"},
};
enum { kPsSemitones, kPsCents, kPsQuality, kPsMix };

constexpr const wchar_t* kKeyNames[] = {L"C", L"C#", L"D", L"D#", L"E", L"F", L"F#", L"G", L"G#", L"A", L"A#", L"B"};
constexpr const wchar_t* kScaleNames[] = {TrKey(L"半音全部"), TrKey(L"メジャー"), TrKey(L"マイナー"), TrKey(L"ペンタトニック (メジャー)"),
                                          TrKey(L"ペンタトニック (マイナー)")};
constexpr EffectParam kAutotuneParams[] = {
    {.name = "key", .label = TrKey(L"キー"), .tooltip = TrKey(L"音階の始めの音"),
     .type = EffectParamType::Choice, .min = 0, .max = 11, .initial = 0, .step = 1, .choices = kKeyNames},
    {.name = "scale", .label = TrKey(L"音階"), .tooltip = TrKey(L"この音階の一番近い音へ直します。半音全部: どの半音にも"),
     .type = EffectParamType::Choice, .min = 0, .max = 4, .initial = 0, .step = 1, .choices = kScaleNames},
    {.name = "speed", .label = TrKey(L"直す速さ (ms)"), .tooltip = TrKey(L"0 でいきなり直します (ロボットのような声)。大きいほどゆっくり自然に"),
     .min = 0, .max = 500, .initial = 20, .step = 1, .unit = "ms"},
    {.name = "amount", .label = TrKey(L"直す強さ (%)"), .tooltip = TrKey(L"100% で音階の音ちょうどに、50% で半分だけ近づけます"),
     .min = 0, .max = 100, .initial = 100, .step = 1, .unit = "%"},
};
enum { kAtKey, kAtScale, kAtSpeed, kAtAmount };

// 塊の長さ: 48 kHz で `base` のとき、レート `sampleRate` で同じ時間になる 2 の累乗。
int FrameSizeFor(int base, int sampleRate) {
    const double want = static_cast<double>(base) * sampleRate / 48000.0;
    int n = 256;
    while (n < 8192 && n * 1.414 < want) n *= 2;
    return n;
}

// ---- ピッチシフター (位相ボコーダー) ----

class PitchShift final : public Effect {
public:
    PitchShift() {
        for (size_t i = 0; i < std::size(kPitchShiftParams); ++i) target_[i] = kPitchShiftParams[i].initial;
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        maxSize_ = FrameSizeFor(kQualitySizes[std::size(kQualitySizes) - 1], io_.sampleRate);
        const size_t n = static_cast<size_t>(maxSize_);
        for (int c = 0; c < io_.channels; ++c) {
            Chan& ch = chans_[static_cast<size_t>(c)];
            ch.inFifo.assign(n, 0.f);
            ch.outFifo.assign(n, 0.f);
            ch.accum.assign(n * 2, 0.f);
            ch.lastPhase.assign(n / 2 + 1, 0.f);
            ch.sumPhase.assign(n / 2 + 1, 0.f);
            ch.dry.assign(n, 0.f);
        }
        work_.assign(n, {});
        anaMagn_.assign(n / 2 + 1, 0.f);
        anaPhase_.assign(n / 2 + 1, 0.f);
        anaFreq_.assign(n / 2 + 1, 0.f);
        peaks_.assign(n / 2 + 1, 0);
        syn_.assign(n / 2 + 1, {});
        window_.assign(n, 0.f);
        for (size_t q = 0; q < std::size(kQualitySizes); ++q) ffts_[q].Prepare(std::min(maxSize_, FrameSizeFor(kQualitySizes[q], io_.sampleRate)));
        mix_.SetTime(io_.sampleRate, kSmoothMs);
        mix_.SetTarget(target_[kPsMix] * 0.01f);
        mix_.Snap();
        Resize(Quality());
    }

    void Set(std::span<const float> values) override {
        for (size_t i = 0; i < std::size(kPitchShiftParams); ++i) target_[i] = ParamValue(values, kPitchShiftParams, i);
        mix_.SetTarget(target_[kPsMix] * 0.01f);
        if (!primed_) mix_.Snap();
        primed_ = true;
        if (size_ > 0 && Quality() != quality_) Resize(Quality());  // 塊の長さが変わる: 作り直す (メモリは Prepare で最大を取ってある)
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0 || size_ <= 0) return;
        const size_t count = io_.Count(frames);
        CleanInput(samples, count);
        const float ratio = std::exp2((target_[kPsSemitones] + target_[kPsCents] * 0.01f) / 12.f);
        // 塊の入れ物の読み書きのずれ (smb の inFifoLatency)。音の遅れはこれと 1 回のずらし (hop) を足した size_
        // (最新の hop が入った所で塊を作り、その塊の古い端の hop 分を次の hop の間に出す)。
        const int latency = size_ - size_ / kOverlap;
        for (int f = 0; f < frames; ++f) {
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            const float mix = mix_.Next();
            for (int c = 0; c < io_.channels; ++c) {
                Chan& ch = chans_[static_cast<size_t>(c)];
                const float x = frame[c];
                ch.inFifo[static_cast<size_t>(rover_)] = x;
                const float wet = ch.outFifo[static_cast<size_t>(rover_ - latency)];
                // 元の音も同じだけ (size_) 遅らせる (遅れの輪)。
                const float late = ch.dry[static_cast<size_t>(dryPos_)];
                ch.dry[static_cast<size_t>(dryPos_)] = x;
                frame[c] = late * (1.f - mix) + wet * mix;
            }
            if (++dryPos_ >= size_) dryPos_ = 0;
            if (++rover_ >= size_) {
                rover_ = latency;
                for (int c = 0; c < io_.channels; ++c) Frame(chans_[static_cast<size_t>(c)], ratio);
                fresh_ = false;
            }
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override {
        for (int c = 0; c < io_.channels; ++c) {
            Chan& ch = chans_[static_cast<size_t>(c)];
            std::fill(ch.inFifo.begin(), ch.inFifo.end(), 0.f);
            std::fill(ch.outFifo.begin(), ch.outFifo.end(), 0.f);
            std::fill(ch.accum.begin(), ch.accum.end(), 0.f);
            std::fill(ch.lastPhase.begin(), ch.lastPhase.end(), 0.f);
            std::fill(ch.sumPhase.begin(), ch.sumPhase.end(), 0.f);
            std::fill(ch.dry.begin(), ch.dry.end(), 0.f);
        }
        rover_ = size_ - size_ / kOverlap;
        dryPos_ = 0;
        fresh_ = true;
    }

    double Tail() const override { return size_ > 0 ? static_cast<double>(size_) / io_.sampleRate : 0.0; }

private:
    struct Chan {
        std::vector<float> inFifo, outFifo, accum, lastPhase, sumPhase, dry;
    };

    int Quality() const { return std::clamp(static_cast<int>(std::lround(target_[kPsQuality])), 0, static_cast<int>(std::size(kQualitySizes)) - 1); }

    void Resize(int quality) {
        quality_ = quality;
        size_ = ffts_[static_cast<size_t>(quality)].Size();
        for (int k = 0; k < size_; ++k) window_[static_cast<size_t>(k)] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * kPi * k / size_));
        Reset();
    }

    // 1 つの塊: 分ける → 周波数をずらす → 戻して重ねる。ずらし方はピークの位相ロック (Laroche・Dolson): 大きさの
    // 山 (ピーク) ごとに、山とまわりのビン (隣の山との谷まで) をまとめて同じ数のビンだけずらし、まわりのビンの
    // 位相は 山との差 をそのまま保つ (窓の形が崩れず、音が揺れない)。山の位相は 新しい周波数 × ずらす間隔 ずつ進める。
    void Frame(Chan& ch, float ratio) {
        const int n = size_, half = n / 2, hop = n / kOverlap;
        const double binHz = static_cast<double>(io_.sampleRate) / n;
        const double expect = 2.0 * kPi * hop / n;  // 1 つずらす間に、ビンの真ん中の周波数で進む位相
        for (int k = 0; k < n; ++k) work_[static_cast<size_t>(k)] = {ch.inFifo[static_cast<size_t>(k)] * window_[static_cast<size_t>(k)], 0.f};
        const Fft& fft = ffts_[static_cast<size_t>(quality_)];
        fft.Transform(work_.data(), false);
        for (int k = 0; k <= half; ++k) {
            const std::complex<float> v = work_[static_cast<size_t>(k)];
            const float phase = std::arg(v);
            double delta = static_cast<double>(phase - ch.lastPhase[static_cast<size_t>(k)]) - k * expect;
            ch.lastPhase[static_cast<size_t>(k)] = phase;
            delta -= 2.0 * kPi * std::round(delta / (2.0 * kPi));  // −π..π に
            anaMagn_[static_cast<size_t>(k)] = std::abs(v);
            anaPhase_[static_cast<size_t>(k)] = phase;
            anaFreq_[static_cast<size_t>(k)] = static_cast<float>((k + delta * kOverlap / (2.0 * kPi)) * binHz);  // 本当の周波数
        }
        // 山を探す。
        int peakCount = 0;
        for (int k = 0; k <= half; ++k) {
            const float m = anaMagn_[static_cast<size_t>(k)];
            if (m > 0 && (k == 0 || m > anaMagn_[static_cast<size_t>(k - 1)]) && (k == half || m >= anaMagn_[static_cast<size_t>(k + 1)]))
                peaks_[static_cast<size_t>(peakCount++)] = k;
        }
        std::fill(syn_.begin(), syn_.begin() + half + 1, std::complex<float>{});
        for (int i = 0; i < peakCount; ++i) {
            const int p = peaks_[static_cast<size_t>(i)];
            // 山の受け持ち: 前の山との谷の次から、次の山との谷まで (端は 0 と half)。
            int lo = 0, hi = half;
            if (i > 0) lo = Valley(peaks_[static_cast<size_t>(i - 1)], p) + 1;
            if (i + 1 < peakCount) hi = Valley(p, peaks_[static_cast<size_t>(i + 1)]);
            const double freq = anaFreq_[static_cast<size_t>(p)] * static_cast<double>(ratio);
            // ずらすビンの数 = 周波数の増えた分 (比 1 なら 0: 元の塊がそのまま戻る)。
            const int shift = static_cast<int>(std::lround(anaFreq_[static_cast<size_t>(p)] * (static_cast<double>(ratio) - 1.0) / binHz));
            const int to = p + shift;
            // 山の位相: 前の塊のその場所の位相から、新しい周波数で進める (始めの塊は分けたときの位相)。
            const double advance = 2.0 * kPi * freq * hop / io_.sampleRate;
            const float peakPhase = fresh_ || to < 0 || to > half ? anaPhase_[static_cast<size_t>(p)]
                                                                  : static_cast<float>(std::remainder(ch.sumPhase[static_cast<size_t>(to)] + advance, 2.0 * kPi));
            for (int k = lo; k <= hi; ++k) {
                const int t = k + shift;
                if (t < 0 || t > half) continue;
                const float ph = peakPhase + anaPhase_[static_cast<size_t>(k)] - anaPhase_[static_cast<size_t>(p)];
                syn_[static_cast<size_t>(t)] += std::polar(anaMagn_[static_cast<size_t>(k)], ph);
            }
        }
        for (int k = 0; k <= half; ++k) {
            const std::complex<float> v = syn_[static_cast<size_t>(k)];
            if (std::abs(v) > 0) ch.sumPhase[static_cast<size_t>(k)] = std::arg(v);
            work_[static_cast<size_t>(k)] = v;
        }
        for (int k = half + 1; k < n; ++k) work_[static_cast<size_t>(k)] = std::conj(work_[static_cast<size_t>(n - k)]);
        fft.Transform(work_.data(), true);
        // 窓を掛けて重ねる。分けると戻すの 2 回のハンの窓を 4 分の 1 ずつずらして足すと 1.5 倍なので割る。
        constexpr float kOlaGain = 1.f / 1.5f;
        for (int k = 0; k < n; ++k) ch.accum[static_cast<size_t>(k)] += work_[static_cast<size_t>(k)].real() * window_[static_cast<size_t>(k)] * kOlaGain;
        for (int k = 0; k < hop; ++k) ch.outFifo[static_cast<size_t>(k)] = Undenormal(ch.accum[static_cast<size_t>(k)]);
        std::copy(ch.accum.begin() + hop, ch.accum.begin() + n + hop, ch.accum.begin());
        std::copy(ch.inFifo.begin() + hop, ch.inFifo.begin() + n, ch.inFifo.begin());
    }

    // 山 a と b の間で一番小さいビン。
    int Valley(int a, int b) const {
        int v = a + 1;
        for (int k = a + 1; k < b; ++k)
            if (anaMagn_[static_cast<size_t>(k)] < anaMagn_[static_cast<size_t>(v)]) v = k;
        return std::min(v, b - 1);
    }

    std::array<float, std::size(kPitchShiftParams)> target_{};
    Layout io_;
    Smoother mix_;
    std::array<Chan, kMaxChannels> chans_;
    std::array<Fft, std::size(kQualitySizes)> ffts_;  // 質ごとに Prepare で用意 (音のスレッドでメモリを取らない)
    std::vector<std::complex<float>> work_;
    std::vector<std::complex<float>> syn_;  // ずらした後 (正の周波数だけ)
    std::vector<float> anaMagn_, anaPhase_, anaFreq_, window_;
    std::vector<int> peaks_;
    int maxSize_ = 0, size_ = 0, quality_ = -1, rover_ = 0, dryPos_ = 0;
    bool primed_ = false, fresh_ = true;  // fresh_: 次の塊が初め (山の位相は分けたときのまま)
};

// ---- オートチューン (YIN + TD-PSOLA) ----

constexpr double kMinHz = 80.0, kMaxHz = 1000.0;  // 測る高さの範囲 (声)
constexpr double kDetectEvery = 0.005;            // 測る間隔 (秒)
constexpr double kUnvoicedSpacing = 0.005;        // 声でないときの並べ直しの間隔 (秒)
constexpr float kVoicedAperiodicity = 0.25f;      // YIN の値がこれより小さければ声
constexpr float kVoicedLevelDb = -55.f;

class Autotune final : public Effect {
public:
    Autotune() {
        for (size_t i = 0; i < std::size(kAutotuneParams); ++i) target_[i] = kAutotuneParams[i].initial;
        for (auto& r : readout_) r.store(0.f, std::memory_order_relaxed);
    }

    void Prepare(int sampleRate, int channels) override {
        io_.Prepare(sampleRate, channels);
        maxPeriod_ = static_cast<int>(std::ceil(io_.sampleRate / kMinHz));
        decimate_ = std::max(1, io_.sampleRate / 24000);
        int ring = 1;
        while (ring < 8 * maxPeriod_ + 64) ring *= 2;  // 入る音は読む所より約 5 周期前まで要る
        ringMask_ = ring - 1;
        for (int c = 0; c < io_.channels; ++c) {
            input_[static_cast<size_t>(c)].assign(static_cast<size_t>(ring), 0.f);
            output_[static_cast<size_t>(c)].assign(static_cast<size_t>(ring), 0.f);
        }
        weight_.assign(static_cast<size_t>(ring), 0.f);
        maxLagD_ = maxPeriod_ / decimate_ + 2;
        minLagD_ = std::max(2, static_cast<int>(io_.sampleRate / kMaxHz) / decimate_);
        monoD_.assign(static_cast<size_t>(maxLagD_ * 4), 0.f);  // 長さ 2 × maxLag の輪を 2 回書く
        yin_.assign(static_cast<size_t>(maxLagD_ + 2), 0.f);
        detectEvery_ = std::max(16, static_cast<int>(kDetectEvery * io_.sampleRate));
        unvoiced_ = std::max(16, static_cast<int>(kUnvoicedSpacing * io_.sampleRate));
        Reset();
    }

    void Set(std::span<const float> values) override {
        for (size_t i = 0; i < std::size(kAutotuneParams); ++i) target_[i] = ParamValue(values, kAutotuneParams, i);
    }

    void Process(float* samples, int frames, const EffectContext&) override {
        if (!samples || frames <= 0 || weight_.empty()) return;
        const size_t count = io_.Count(frames);
        CleanInput(samples, count);
        const float speedMs = target_[kAtSpeed];
        const float follow = speedMs > 0 ? FollowCoef(io_.sampleRate, speedMs) : 0.f;
        const int delayIn = 2 * maxPeriod_;
        for (int f = 0; f < frames; ++f) {
            float* frame = samples + static_cast<size_t>(f) * static_cast<size_t>(io_.stride);
            const int64_t n = now_;
            float mono = 0;
            for (int c = 0; c < io_.channels; ++c) {
                input_[static_cast<size_t>(c)][static_cast<size_t>(n & ringMask_)] = frame[c];
                mono += frame[c];
            }
            mono /= static_cast<float>(io_.channels);
            levelSum_ += mono * mono;
            decimSum_ += mono;
            if (++decimCount_ >= decimate_) {
                PushDecimated(decimSum_ / static_cast<float>(decimate_));
                decimSum_ = 0;
                decimCount_ = 0;
            }
            if (++sinceDetect_ >= detectEvery_) {
                Detect();
                sinceDetect_ = 0;
            }
            // 直す量 (半音) を目標へ。
            correction_ = targetCorrection_ + (correction_ - targetCorrection_) * follow;
            // 置く所 (遅れた時間) までの波を並べる。
            const int64_t place = n - delayIn;
            while (outMark_ <= static_cast<double>(place)) PlaceGrain();
            // 読む所: 置き終わった所。重みで割って、読んだら空ける。
            const int64_t read = place - maxPeriod_ - 1;
            const size_t ri = static_cast<size_t>(read & ringMask_);
            const float w = weight_[ri];
            const float scale = w > 1e-6f ? 1.f / std::max(w, 0.2f) : 0.f;  // (重なりの薄い所を大きくしすぎない)
            for (int c = 0; c < io_.channels; ++c) {
                float& o = output_[static_cast<size_t>(c)][ri];
                frame[c] = read >= 0 ? o * scale : 0.f;
                o = 0;
            }
            weight_[ri] = 0;
            ++now_;
        }
        if (CleanOutput(samples, count)) Reset();
    }

    void Reset() override {
        for (int c = 0; c < io_.channels; ++c) {
            std::fill(input_[static_cast<size_t>(c)].begin(), input_[static_cast<size_t>(c)].end(), 0.f);
            std::fill(output_[static_cast<size_t>(c)].begin(), output_[static_cast<size_t>(c)].end(), 0.f);
        }
        std::fill(weight_.begin(), weight_.end(), 0.f);
        std::fill(monoD_.begin(), monoD_.end(), 0.f);
        now_ = 0;
        monoPos_ = 0;
        monoAt_ = 0;
        inMark_ = outMark_ = 0;
        period_ = static_cast<float>(unvoiced_);
        voiced_ = false;
        correction_ = targetCorrection_ = 0;
        lastTarget_ = -1;
        levelSum_ = decimSum_ = 0;
        decimCount_ = sinceDetect_ = 0;
        readout_[kReadVoiced].store(0.f, std::memory_order_relaxed);
    }

    double Tail() const override { return 3.0 * maxPeriod_ / io_.sampleRate; }

    int Readout(std::span<float> out) const override {
        const int n = std::min(static_cast<int>(out.size()), static_cast<int>(kReadCount));
        for (int i = 0; i < n; ++i) out[static_cast<size_t>(i)] = readout_[static_cast<size_t>(i)].load(std::memory_order_relaxed);
        return n;
    }

private:
    void PushDecimated(float x) {
        // 輪を 2 回書いて、最新の 2 × maxLag 個を続けて読めるように (Newest)。
        const int len = maxLagD_ * 2;
        monoAt_ = (monoAt_ + 1) % len;
        monoD_[static_cast<size_t>(monoAt_)] = monoD_[static_cast<size_t>(monoAt_ + len)] = x;
        ++monoPos_;
    }

    void Detect() {
        const float levelDb = GainToDb(std::sqrt(levelSum_ / static_cast<float>(detectEvery_)));
        levelSum_ = 0;
        const PitchEstimate e = EstimatePeriod(monoD_.data() + monoAt_ + 1, maxLagD_, minLagD_, maxLagD_ - 1, yin_);
        const bool voiced = monoPos_ >= maxLagD_ * 2 && e.period > 0 && e.aperiodicity < kVoicedAperiodicity && levelDb > kVoicedLevelDb;
        voiced_ = voiced;
        if (!voiced) {
            targetCorrection_ = 0;
            readout_[kReadVoiced].store(0.f, std::memory_order_relaxed);
            return;
        }
        period_ = e.period * static_cast<float>(decimate_);
        const float midi = MidiOfHz(static_cast<float>(io_.sampleRate) / period_);
        const int key = static_cast<int>(std::lround(target_[kAtKey]));
        const Scale scale = static_cast<Scale>(std::clamp(static_cast<int>(std::lround(target_[kAtScale])), 0, 4));
        int note = NearestNote(midi, key, scale);
        // 境めでパタパタしない: 前の音から少ししか離れていなければ前のまま。
        if (lastTarget_ >= 0 && lastTarget_ != note && std::abs(midi - static_cast<float>(lastTarget_)) < std::abs(midi - static_cast<float>(note)) + 0.1f &&
            InScale(scale, ((lastTarget_ - key) % 12 + 12) % 12))
            note = lastTarget_;
        lastTarget_ = note;
        targetCorrection_ = (static_cast<float>(note) - midi) * target_[kAtAmount] * 0.01f;
        readout_[kReadVoiced].store(1.f, std::memory_order_relaxed);
        readout_[kReadMidi].store(midi, std::memory_order_relaxed);
        readout_[kReadTarget].store(static_cast<float>(note), std::memory_order_relaxed);
    }

    // 波 1 つ: 入る音の周期の印のうち出す印に一番近い所から、2 周期分を窓で切り、出す印に重ねる。
    void PlaceGrain() {
        const double tin = voiced_ ? std::clamp(static_cast<double>(period_), 8.0, static_cast<double>(maxPeriod_)) : static_cast<double>(unvoiced_);
        const double ratio = voiced_ ? std::exp2(static_cast<double>(correction_) / 12.0) : 1.0;
        const double tout = tin / ratio;
        while (inMark_ + tin * 0.5 < outMark_) inMark_ += tin;
        if (inMark_ > outMark_ + tin) inMark_ = outMark_;  // (周期が急に変わったとき)
        const int64_t inC = std::llround(inMark_), outC = std::llround(outMark_);
        const int half = static_cast<int>(tin);
        for (int j = -half; j <= half; ++j) {
            const float w = static_cast<float>(0.5 + 0.5 * std::cos(kPi * j / (half + 1)));
            const size_t oi = static_cast<size_t>((outC + j) & ringMask_), ii = static_cast<size_t>((inC + j) & ringMask_);
            weight_[oi] += w;
            for (int c = 0; c < io_.channels; ++c) output_[static_cast<size_t>(c)][oi] += w * input_[static_cast<size_t>(c)][ii];
        }
        outMark_ += tout;
        // 入る印も同じ周期で進めておく (比 1 なら出す印と同じ所: 周期が変わっても元の音がそのまま遅れて出る)。
        while (inMark_ + tin * 0.5 < outMark_) inMark_ += tin;
    }

    std::array<float, std::size(kAutotuneParams)> target_{};
    Layout io_;
    std::array<std::vector<float>, kMaxChannels> input_, output_;
    std::vector<float> weight_, monoD_, yin_;
    std::array<std::atomic<float>, kReadCount> readout_;
    int maxPeriod_ = 600, decimate_ = 2, ringMask_ = 0, maxLagD_ = 0, minLagD_ = 0, detectEvery_ = 240, unvoiced_ = 240;
    int decimCount_ = 0, sinceDetect_ = 0, lastTarget_ = -1, monoAt_ = 0;
    int64_t now_ = 0, monoPos_ = 0;
    double inMark_ = 0, outMark_ = 0;
    float period_ = 240, correction_ = 0, targetCorrection_ = 0, levelSum_ = 0, decimSum_ = 0;
    bool voiced_ = false;
};

// 音階 (キーからの半音の数のビット)。
constexpr uint16_t kScaleBits[] = {
    0xFFF,                                                               // 半音全部
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 11),  // メジャー
    (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10),  // マイナー (自然的短音階)
    (1 << 0) | (1 << 2) | (1 << 4) | (1 << 7) | (1 << 9),                         // ペンタトニック (メジャー)
    (1 << 0) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 10),                        // ペンタトニック (マイナー)
};

}  // namespace

bool InScale(Scale scale, int semitoneFromKey) {
    const int s = std::clamp(static_cast<int>(scale), 0, static_cast<int>(std::size(kScaleBits)) - 1);
    return (kScaleBits[s] >> (((semitoneFromKey % 12) + 12) % 12)) & 1;
}

std::string NoteName(int midi) {
    static constexpr const char* kNames[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int pc = ((midi % 12) + 12) % 12;
    const int octave = (midi - pc) / 12 - 1;
    return std::string(kNames[pc]) + std::to_string(octave);
}

int NearestNote(float midi, int key, Scale scale) {
    const int center = static_cast<int>(std::lround(midi));
    int best = center;
    float bestDistance = 1e9f;
    for (int d = -7; d <= 7; ++d) {
        const int note = center + d;
        if (!InScale(scale, note - key)) continue;
        const float distance = std::abs(static_cast<float>(note) - midi);
        if (distance < bestDistance) {
            bestDistance = distance;
            best = note;
        }
    }
    return best;
}

PitchEstimate EstimatePeriod(const float* x, int window, int minLag, int maxLag, std::span<float> norm, float threshold) {
    PitchEstimate out;
    if (!x || window <= 0 || minLag < 2 || maxLag <= minLag || norm.size() < static_cast<size_t>(maxLag + 2)) return out;
    // 差の関数 d(τ) と、累積平均で正規化した d'(τ) = d(τ) τ / Σ_{1..τ} d。
    double running = 0;
    norm[0] = 1;
    for (int tau = 1; tau <= maxLag + 1; ++tau) {
        double d = 0;
        for (int j = 0; j < window; ++j) {
            const double diff = static_cast<double>(x[j]) - x[j + tau];
            d += diff * diff;
        }
        running += d;
        norm[static_cast<size_t>(tau)] = running > 0 ? static_cast<float>(d * tau / running) : 1.f;
    }
    int best = -1;
    for (int tau = minLag; tau <= maxLag; ++tau) {
        if (norm[static_cast<size_t>(tau)] < threshold) {
            while (tau + 1 <= maxLag && norm[static_cast<size_t>(tau + 1)] < norm[static_cast<size_t>(tau)]) ++tau;
            best = tau;
            break;
        }
    }
    if (best < 0) {  // しきい値より下が無い: 一番小さい所 (確からしさは低い)
        best = minLag;
        for (int tau = minLag; tau <= maxLag; ++tau)
            if (norm[static_cast<size_t>(tau)] < norm[static_cast<size_t>(best)]) best = tau;
    }
    // 放物線で小数の周期に。
    const float a = norm[static_cast<size_t>(best - 1)], b = norm[static_cast<size_t>(best)], c = norm[static_cast<size_t>(best + 1)];
    const float denom = a - 2 * b + c;
    const float shift = std::abs(denom) > 1e-9f ? std::clamp(0.5f * (a - c) / denom, -0.5f, 0.5f) : 0.f;
    out.period = static_cast<float>(best) + shift;
    out.aperiodicity = b;
    return out;
}

std::span<const EffectParam> PitchShiftParams() { return kPitchShiftParams; }
std::span<const EffectParam> AutotuneParams() { return kAutotuneParams; }

std::unique_ptr<Effect> CreatePitchShift() { return std::make_unique<PitchShift>(); }
std::unique_ptr<Effect> CreateAutotune() { return std::make_unique<Autotune>(); }

}  // namespace rm::audio::dsp
