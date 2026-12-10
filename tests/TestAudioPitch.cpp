// 音の効果 段階 ⑥ ピッチ (docs/AUDIO_MIXER.md 12 章) のテスト: FFT・ピッチシフター (高さ 0 で元の音が遅れて出る・
// 1 オクターブ上げ下げ)・音階と一番近い音・YIN で周期を測る・オートチューン (直す・強さ 0 でそのまま・測った値を見せる)。
// 無音・NaN・値の端は TestAudioEffects.cpp (組み込みを全部回す) が見る。

#include "Test.h"

#include "rm_engine/audio/runtime/Effect.h"
#include "rm_engine/audio/runtime/dsp/Fft.h"
#include "rm_engine/audio/runtime/dsp/Pitch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <initializer_list>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

using namespace rm;
using namespace rm::audio;

namespace {

constexpr double kTwoPi = 6.283185307179586;

struct NoContext final : EffectContext {
    float BusLevel(int) const override { return 0.f; }
};

std::unique_ptr<Effect> Make(std::string_view id, int sampleRate, int channels,
                             std::initializer_list<std::pair<std::string_view, float>> overrides = {}) {
    const EffectKind* kind = FindBuiltinEffect(id);
    if (!kind) return nullptr;
    std::unique_ptr<Effect> fx = kind->create();
    fx->Prepare(sampleRate, channels);
    std::vector<float> v;
    for (const EffectParam& p : kind->params) {
        float x = p.initial;
        for (const auto& [name, value] : overrides)
            if (name == p.name) x = value;
        v.push_back(x);
    }
    fx->Set(v);
    return fx;
}

void Run(Effect& fx, std::vector<float>& samples, int channels, int block = 480) {
    NoContext ctx;
    const int frames = static_cast<int>(samples.size()) / channels;
    for (int at = 0; at < frames; at += block)
        fx.Process(samples.data() + static_cast<size_t>(at) * static_cast<size_t>(channels), std::min(block, frames - at), ctx);
}

std::vector<float> Sine(double freq, double amplitude, int sampleRate, int frames) {
    std::vector<float> s(static_cast<size_t>(frames));
    for (int f = 0; f < frames; ++f) s[static_cast<size_t>(f)] = static_cast<float>(amplitude * std::sin(kTwoPi * freq * f / sampleRate));
    return s;
}

// [from, to) の周波数 `freq` の振幅 (ハンの窓)。
double Amplitude(const std::vector<float>& s, int from, int to, double freq, int sampleRate) {
    double re = 0, im = 0, wsum = 0;
    const int n = to - from;
    for (int i = 0; i < n; ++i) {
        const double w = 0.5 - 0.5 * std::cos(kTwoPi * i / (n - 1));
        const double x = s[static_cast<size_t>(from + i)] * w;
        re += x * std::cos(kTwoPi * freq * i / sampleRate);
        im -= x * std::sin(kTwoPi * freq * i / sampleRate);
        wsum += w;
    }
    return 2.0 * std::sqrt(re * re + im * im) / wsum;
}

// 出た音の周期を YIN で測った周波数 (Hz)。
double MeasuredHz(const std::vector<float>& s, int from, int sampleRate) {
    std::vector<float> scratch(1200);
    const dsp::PitchEstimate e = dsp::EstimatePeriod(s.data() + from, 1024, 20, 1000, scratch);
    return e.period > 0 ? sampleRate / e.period : 0.0;
}

}  // namespace

RM_TEST(AudioPitch_FftRoundTripAndBins) {
    dsp::Fft fft;
    fft.Prepare(256);
    CHECK(fft.Size() == 256);
    std::vector<std::complex<float>> x(256);
    for (int i = 0; i < 256; ++i) x[static_cast<size_t>(i)] = {static_cast<float>(std::cos(kTwoPi * 8 * i / 256)), 0.f};
    const std::vector<std::complex<float>> in = x;
    fft.Transform(x.data(), false);
    // 8 番と 248 番 (負の周波数) に N/2 ずつ。ほかは 0。
    CHECK(std::abs(std::abs(x[8]) - 128.f) < 1e-2f && std::abs(std::abs(x[248]) - 128.f) < 1e-2f);
    for (int k = 0; k < 256; ++k)
        if (k != 8 && k != 248) CHECK(std::abs(x[static_cast<size_t>(k)]) < 1e-2f);
    fft.Transform(x.data(), true);
    for (int i = 0; i < 256; ++i) CHECK(std::abs(x[static_cast<size_t>(i)] - in[static_cast<size_t>(i)]) < 1e-4f);
}

RM_TEST(AudioPitch_ShifterZeroIsADelayedCopy) {
    const int sr = 48000;
    auto fx = Make("pitchshift", sr, 1, {{"quality", 1.f}});
    const std::vector<float> in = Sine(440, 0.5, sr, sr / 2);
    std::vector<float> s = in;
    Run(*fx, s, 1);
    const int latency = 2048;  // 質: 2048 の塊 (4 分の 1 ずつずらす。遅れは塊の長さ)
    double err = 0;
    for (int f = latency + 4096; f < sr / 2; ++f) err = std::max(err, static_cast<double>(std::abs(s[static_cast<size_t>(f)] - in[static_cast<size_t>(f - latency)])));
    CHECK(err < 0.01);
    CHECK(std::abs(fx->Tail() - 2048.0 / sr) < 1e-9);
}

RM_TEST(AudioPitch_ShifterMovesAnOctave) {
    const int sr = 48000;
    for (const auto& [semitones, expect] : {std::pair{12.f, 880.0}, std::pair{-12.f, 220.0}, std::pair{7.f, 440.0 * std::exp2(7.0 / 12.0)}}) {
        auto fx = Make("pitchshift", sr, 1, {{"semitones", semitones}});
        std::vector<float> s = Sine(440, 0.5, sr, sr / 2);
        Run(*fx, s, 1);
        const int from = sr / 8, to = sr / 2;
        const double moved = Amplitude(s, from, to, expect, sr), stayed = Amplitude(s, from, to, 440, sr);
        CHECK(moved > 0.35);         // 動いた先に、ほぼ元の大きさ
        CHECK(stayed < moved * 0.05);  // 元の高さはほとんど残らない
        CHECK(std::abs(MeasuredHz(s, sr / 4, sr) - expect) < expect * 0.01);
    }
    // 効きの量 0%: 元の音が遅れて出るだけ。
    auto dry = Make("pitchshift", sr, 1, {{"semitones", 12.f}, {"mix", 0.f}});
    const std::vector<float> in = Sine(440, 0.5, sr, sr / 4);
    std::vector<float> d = in;
    Run(*dry, d, 1);
    for (int f = 2048; f < sr / 4; ++f) CHECK(std::abs(d[static_cast<size_t>(f)] - in[static_cast<size_t>(f - 2048)]) < 1e-6f);
}

RM_TEST(AudioPitch_ScalesAndNearestNote) {
    using dsp::NearestNote;
    using dsp::Scale;
    CHECK(dsp::InScale(Scale::Major, 0) && dsp::InScale(Scale::Major, 4) && !dsp::InScale(Scale::Major, 1) && !dsp::InScale(Scale::Major, 6));
    CHECK(dsp::InScale(Scale::Minor, 3) && !dsp::InScale(Scale::Minor, 4));
    CHECK(dsp::InScale(Scale::MinorPentatonic, 10) && !dsp::InScale(Scale::MinorPentatonic, 2));
    for (int s = 0; s < 12; ++s) CHECK(dsp::InScale(Scale::Chromatic, s));
    CHECK(NearestNote(69.3f, 0, Scale::Chromatic) == 69);
    CHECK(NearestNote(69.6f, 0, Scale::Chromatic) == 70);
    CHECK(NearestNote(60.9f, 0, Scale::Major) == 60);   // C# (61) は C メジャーに無い: C (60) の方が近い
    CHECK(NearestNote(61.6f, 0, Scale::Major) == 62);   // D (62) の方が近い
    CHECK(NearestNote(66.0f, 2, Scale::Major) == 66);   // D メジャーの F#
    CHECK(NearestNote(63.4f, 9, Scale::MinorPentatonic) == 64);  // A マイナーペンタ: C D E G A
    CHECK(std::abs(dsp::MidiOfHz(440.f) - 69.f) < 1e-5f && std::abs(dsp::HzOfMidi(57.f) - 220.f) < 1e-3f);
    CHECK(dsp::NoteName(69) == "A4" && dsp::NoteName(60) == "C4" && dsp::NoteName(61) == "C#4" && dsp::NoteName(23) == "B0");
}

RM_TEST(AudioPitch_YinFindsThePeriod) {
    const int sr = 24000;
    std::vector<float> scratch(400);
    for (const double hz : {100.0, 220.0, 333.3, 800.0}) {
        // 倍音を混ぜた声らしい音 (基音より 2 倍音の方が大きくても、基音の周期を見つける)。
        std::vector<float> s(800);
        for (int i = 0; i < 800; ++i)
            s[static_cast<size_t>(i)] = static_cast<float>(0.3 * std::sin(kTwoPi * hz * i / sr) + 0.5 * std::sin(kTwoPi * 2 * hz * i / sr + 0.4) +
                                                           0.2 * std::sin(kTwoPi * 3 * hz * i / sr + 1.1));
        const dsp::PitchEstimate e = dsp::EstimatePeriod(s.data(), 400, 20, 390, scratch);
        CHECK(std::abs(sr / e.period - hz) < hz * 0.005);
        CHECK(e.aperiodicity < 0.15f);
    }
    // 雑音: 確かでない。
    std::vector<float> noise(800);
    uint32_t seed = 7;
    for (float& x : noise) {
        seed = seed * 1664525u + 1013904223u;
        x = static_cast<float>(seed >> 8) / static_cast<float>(1u << 23) - 1.f;
    }
    CHECK(dsp::EstimatePeriod(noise.data(), 400, 20, 390, scratch).aperiodicity > 0.3f);
}

RM_TEST(AudioPitch_AutotuneSnapsToTheScale) {
    const int sr = 48000;
    // A3 から 30 セント高い声 → 半音全部: A3 (220 Hz) へ。直す速さ 0 (すぐ)。
    const double sung = 220.0 * std::exp2(0.3 / 12.0);
    auto fx = Make("autotune", sr, 1, {{"speed", 0.f}});
    std::vector<float> s(static_cast<size_t>(sr));
    for (int i = 0; i < sr; ++i)
        s[static_cast<size_t>(i)] = static_cast<float>(0.3 * std::sin(kTwoPi * sung * i / sr) + 0.15 * std::sin(kTwoPi * 2 * sung * i / sr + 0.5));
    Run(*fx, s, 1);
    CHECK(std::abs(MeasuredHz(s, sr / 2, sr) - 220.0) < 1.5);
    // 測った値: 声・A3 + 30 セント・直す先 A3 (57)。
    std::array<float, dsp::kReadCount> read{};
    CHECK(fx->Readout(read) == dsp::kReadCount);
    CHECK(read[dsp::kReadVoiced] == 1.f);
    CHECK(std::abs(read[dsp::kReadMidi] - 57.3f) < 0.05f);
    CHECK(read[dsp::kReadTarget] == 57.f);
    // C メジャー: 220 Hz × 2^(1.3/12) (A#3 + 30 セント) → B3 (A# は無い。B の方が近い)。
    const double sharp = 220.0 * std::exp2(1.3 / 12.0);
    auto major = Make("autotune", sr, 1, {{"speed", 0.f}, {"scale", 1.f}, {"key", 0.f}});
    std::vector<float> m = Sine(sharp, 0.3, sr, sr);
    Run(*major, m, 1);
    CHECK(std::abs(MeasuredHz(m, sr / 2, sr) - dsp::HzOfMidi(59.f)) < 2.0);
}

RM_TEST(AudioPitch_AutotuneAtZeroIsADelayedCopy) {
    // 直す強さ 0: 波を同じ所に並べ直すだけ = 元の音が遅れて出る (遅れ = 3 × 一番長い周期 + 1)。
    const int sr = 48000;
    auto fx = Make("autotune", sr, 1, {{"amount", 0.f}});
    std::vector<float> in(static_cast<size_t>(sr / 2));
    for (int i = 0; i < sr / 2; ++i) in[static_cast<size_t>(i)] = static_cast<float>(0.3 * std::sin(kTwoPi * 180 * i / sr) + 0.1 * std::sin(kTwoPi * 1234 * i / sr));
    std::vector<float> s = in;
    Run(*fx, s, 1);
    const int latency = 3 * 600 + 1;
    CHECK(std::abs(fx->Tail() - 1800.0 / sr) < 1e-9);
    double err = 0;
    for (int f = latency + 2000; f < sr / 2; ++f) err = std::max(err, static_cast<double>(std::abs(s[static_cast<size_t>(f)] - in[static_cast<size_t>(f - latency)])));
    CHECK(err < 1e-4);
    // 声でない (雑音・無音) ときは見せる値の「声」が 0。
    auto quiet = Make("autotune", sr, 1, {});
    std::vector<float> z(4800, 0.f);
    Run(*quiet, z, 1);
    std::array<float, dsp::kReadCount> read{};
    quiet->Readout(read);
    CHECK(read[dsp::kReadVoiced] == 0.f);
}
