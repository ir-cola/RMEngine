// 音の効果 段階 ④ 色づけ (docs/AUDIO_MIXER.md 10 章) のテスト。数の上で確かめる: 4 倍の計算 (遅れ・折り返しの
// 雑音が減る)・歪みの曲線・ビットクラッシャーの段と間隔・揺らす効果 (溝の周波数・遅れ・大きさの揺れ)・パン・広がり。
// 無音・NaN・値の端は TestAudioEffects.cpp (組み込みを全部回す) が見る。

#include "Test.h"

#include "rm_engine/audio/runtime/Effect.h"
#include "rm_engine/audio/runtime/dsp/Distortion.h"
#include "rm_engine/audio/runtime/dsp/Oversample.h"
#include "rm_engine/audio/runtime/dsp/Stereo.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <set>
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

std::vector<float> Sine(double freq, double amplitude, int sampleRate, int frames, int channels) {
    std::vector<float> s(static_cast<size_t>(frames) * static_cast<size_t>(channels));
    for (int f = 0; f < frames; ++f)
        for (int c = 0; c < channels; ++c) s[static_cast<size_t>(f * channels + c)] = static_cast<float>(amplitude * std::sin(kTwoPi * freq * f / sampleRate));
    return s;
}

// チャンネル `c` の [from, to) の、周波数 `freq` の成分の振幅 (ゲーツェル。窓はハン)。
double Amplitude(const std::vector<float>& s, int channels, int c, int from, int to, double freq, int sampleRate) {
    double re = 0, im = 0, wsum = 0;
    const int n = to - from;
    for (int i = 0; i < n; ++i) {
        const double w = 0.5 - 0.5 * std::cos(kTwoPi * i / (n - 1));
        const double x = s[static_cast<size_t>((from + i) * channels + c)] * w;
        re += x * std::cos(kTwoPi * freq * (from + i) / sampleRate);
        im -= x * std::sin(kTwoPi * freq * (from + i) / sampleRate);
        wsum += w;
    }
    return 2.0 * std::sqrt(re * re + im * im) / wsum;
}

double Rms(const std::vector<float>& s, int channels, int c, int from, int to) {
    double sum = 0;
    for (int f = from; f < to; ++f) sum += static_cast<double>(s[static_cast<size_t>(f * channels + c)]) * s[static_cast<size_t>(f * channels + c)];
    return std::sqrt(sum / std::max(1, to - from));
}

double Db(double ratio) { return 20.0 * std::log10(std::max(ratio, 1e-12)); }

// 正弦波を通したときの大きさの変化 (dB。始めの 0.1 秒は落ち着くのを待つ)。
double SineGainDb(std::string_view id, double freq, std::initializer_list<std::pair<std::string_view, float>> overrides) {
    const int sr = 48000, frames = 14400;
    auto fx = Make(id, sr, 1, overrides);
    std::vector<float> s = Sine(freq, 0.25, sr, frames, 1);
    Run(*fx, s, 1);
    return Db(Rms(s, 1, 0, 4800, frames) / (0.25 / std::sqrt(2.0)));
}

}  // namespace

RM_TEST(AudioColor_OversamplerPassesTheBandAndDelays32) {
    using dsp::Oversampler4;
    // 係数の和は 1 (直流をそのまま通す)・左右対称 (直線位相)。
    const auto& h = Oversampler4::Kernel();
    double sum = 0;
    for (const float x : h) sum += x;
    CHECK(std::abs(sum - 1.0) < 1e-5);
    for (int j = 0; j < 129; ++j) CHECK(std::abs(h[static_cast<size_t>(j)] - h[static_cast<size_t>(128 - j)]) < 1e-7f);
    // 増やして戻すと、元の音が 32 サンプル遅れて出る (聞こえる範囲の正弦波は形が変わらない)。
    const int sr = 48000, frames = 4800;
    for (const double freq : {100.0, 5000.0, 15000.0}) {
        Oversampler4 os;
        os.Prepare(1);
        const std::vector<float> in = Sine(freq, 0.5, sr, frames, 1);
        std::vector<float> out(in.size());
        float up[4];
        for (int f = 0; f < frames; ++f) {
            os.Up(0, in[static_cast<size_t>(f)], up);
            out[static_cast<size_t>(f)] = os.Down(0, up);
        }
        double err = 0;
        for (int f = 200; f < frames; ++f) err = std::max(err, static_cast<double>(std::abs(out[static_cast<size_t>(f)] - in[static_cast<size_t>(f - Oversampler4::kLatency)])));
        CHECK(err < 0.003);
    }
}

RM_TEST(AudioColor_DriveCurves) {
    using dsp::DriveCurve;
    using dsp::DriveShape;
    CHECK(DriveShape(DriveCurve::Clip, 2.f) == 1.f && DriveShape(DriveCurve::Clip, -3.f) == -1.f && DriveShape(DriveCurve::Clip, 0.3f) == 0.3f);
    CHECK(std::abs(DriveShape(DriveCurve::Fold, 1.f) - 1.f) < 1e-6f);
    CHECK(std::abs(DriveShape(DriveCurve::Fold, 2.f)) < 1e-6f);  // 大きい所は折れて戻る
    CHECK(std::abs(DriveShape(DriveCurve::Saturate, 0.01f) - 0.01f) < 1e-5f);  // 小さい音はほぼそのまま
    CHECK(DriveShape(DriveCurve::Saturate, 50.f) <= 1.f);
    CHECK(DriveShape(DriveCurve::Saturate, 0.f, 0.4f) == 0.f);  // 温かさの片寄りでも 0 は 0
    // オーバードライブは上下で違う (下側がゆるい)。ファズは上側を早く切る。
    CHECK(DriveShape(DriveCurve::Overdrive, 3.f) < -DriveShape(DriveCurve::Overdrive, -3.f));
    CHECK(DriveShape(DriveCurve::Fuzz, 2.f) < -DriveShape(DriveCurve::Fuzz, -2.f));
    for (const DriveCurve c : {DriveCurve::Saturate, DriveCurve::Overdrive, DriveCurve::Clip, DriveCurve::Fuzz, DriveCurve::Fold}) CHECK(DriveShape(c, 0.f) == 0.f);
}

RM_TEST(AudioColor_OversamplingCutsAliasing) {
    // 7 kHz を強く切ると 5 倍の 35 kHz の倍音が出る。48 kHz では 48 - 35 = 13 kHz に折り返す。
    const int sr = 48000, frames = 9600;
    std::vector<float> naive = Sine(7000, 0.5, sr, frames, 1);
    for (float& x : naive) x = dsp::DriveShape(dsp::DriveCurve::Clip, x * 8.f);
    auto fx = Make("distortion", sr, 1, {{"type", 0.f}, {"drive", 18.06f}, {"tone", 16000.f}, {"output", 0.f}, {"mix", 100.f}});
    std::vector<float> s = Sine(7000, 0.5, sr, frames, 1);
    Run(*fx, s, 1);
    const double aliasNaive = Amplitude(naive, 1, 0, 2400, frames, 13000, sr);
    const double aliasOver = Amplitude(s, 1, 0, 2400, frames, 13000, sr);
    const double fundamental = Amplitude(s, 1, 0, 2400, frames, 7000, sr);
    CHECK(aliasNaive > 0.02);                    // そのままだとはっきり聞こえる
    CHECK(Db(aliasOver / aliasNaive) < -30);     // 4 倍で計算すると 30 dB 以上小さい
    CHECK(Db(aliasOver / fundamental) < -50);
}

RM_TEST(AudioColor_SaturatorWarmthAddsEvenHarmonics) {
    const int sr = 48000, frames = 9600;
    auto plain = Make("saturator", sr, 1, {{"drive", 12.f}, {"warmth", 0.f}});
    auto warm = Make("saturator", sr, 1, {{"drive", 12.f}, {"warmth", 100.f}});
    std::vector<float> a = Sine(500, 0.5, sr, frames, 1), b = a;
    Run(*plain, a, 1);
    Run(*warm, b, 1);
    // 温かさ 0: 上下対称なので偶数 (2 倍) の倍音はほぼ無く、奇数 (3 倍) はある。温かさ 100: 2 倍がはっきり出る。
    CHECK(Amplitude(a, 1, 0, 2400, frames, 1500, sr) > 0.05);
    CHECK(Amplitude(a, 1, 0, 2400, frames, 1000, sr) < 0.001);
    CHECK(Amplitude(b, 1, 0, 2400, frames, 1000, sr) > 0.03);
    // 直流は残らない。
    double mean = 0;
    for (int f = 4800; f < frames; ++f) mean += b[static_cast<size_t>(f)];
    CHECK(std::abs(mean / (frames - 4800)) < 0.01);
    // 効きの量 0%: 元の音が 32 サンプル遅れて出るだけ。
    auto dry = Make("saturator", sr, 1, {{"mix", 0.f}});
    std::vector<float> in = Sine(440, 0.5, sr, 2000, 1), out = in;
    Run(*dry, out, 1);
    for (int f = 32; f < 2000; ++f) CHECK(std::abs(out[static_cast<size_t>(f)] - in[static_cast<size_t>(f - 32)]) < 1e-6f);
}

RM_TEST(AudioColor_OverdriveToneAndDistortionTypes) {
    // 音色を下げると高い倍音が減る。
    const int sr = 48000, frames = 9600;
    auto bright = Make("overdrive", sr, 1, {{"tone", 12000.f}});
    auto dark = Make("overdrive", sr, 1, {{"tone", 800.f}});
    std::vector<float> a = Sine(440, 0.5, sr, frames, 1), b = a;
    Run(*bright, a, 1);
    Run(*dark, b, 1);
    CHECK(Amplitude(b, 1, 0, 2400, frames, 440 * 7, sr) < Amplitude(a, 1, 0, 2400, frames, 440 * 7, sr) * 0.2);
    // 型で音が変わる。
    std::vector<std::vector<float>> outs;
    for (float type : {0.f, 1.f, 2.f}) {
        auto fx = Make("distortion", sr, 1, {{"type", type}, {"drive", 12.f}});
        std::vector<float> s = Sine(440, 0.5, sr, 4800, 1);
        Run(*fx, s, 1);
        outs.push_back(s);
    }
    CHECK(outs[0] != outs[1] && outs[1] != outs[2] && outs[0] != outs[2]);
}

RM_TEST(AudioColor_BitcrusherStepsAndHolds) {
    const int sr = 48000;
    // 1 ビット: -1・0・1 の 3 つだけ。
    auto one = Make("bitcrusher", sr, 1, {{"bits", 1.f}, {"rate", 48000.f}});
    std::vector<float> s = Sine(300, 0.9, sr, 4800, 1);
    Run(*one, s, 1);
    std::set<float> values(s.begin(), s.end());
    CHECK(values.size() <= 3);
    for (const float v : values) CHECK(v == -1.f || v == 0.f || v == 1.f);
    // 1000 Hz: 48 サンプルずつ同じ値。
    auto slow = Make("bitcrusher", sr, 1, {{"bits", 16.f}, {"rate", 1000.f}});
    std::vector<float> r = Sine(100, 0.5, sr, 4800, 1);
    Run(*slow, r, 1);
    int changes = 0;
    for (size_t i = 1; i < r.size(); ++i) changes += r[i] != r[i - 1];
    CHECK(changes >= 95 && changes <= 100);
    // 8 ビット: 値は 1/128 の段に乗る。
    auto eight = Make("bitcrusher", sr, 1, {{"bits", 8.f}, {"rate", 48000.f}});
    std::vector<float> e = Sine(300, 0.7, sr, 1000, 1);
    Run(*eight, e, 1);
    for (const float v : e) CHECK(std::abs(v * 128.f - std::round(v * 128.f)) < 1e-4f);
}

RM_TEST(AudioColor_ChorusDelaysAndSpreads) {
    const int sr = 48000;
    // 量 0%: そのまま。
    auto dry = Make("chorus", sr, 2, {{"mix", 0.f}});
    std::vector<float> in = Sine(440, 0.5, sr, 4800, 2), out = in;
    Run(*dry, out, 2);
    CHECK(in == out);
    // 深さ 0・声 1・量 100%: 遅れ (10 ms) だけ遅れた元の音。
    auto delayed = Make("chorus", sr, 1, {{"depth", 0.f}, {"delay", 10.f}, {"voices", 1.f}, {"mix", 100.f}});
    std::vector<float> s(4800, 0.f);
    s[100] = 1.f;
    Run(*delayed, s, 1);
    CHECK(std::abs(s[580] - 1.f) < 1e-4f);
    for (size_t i = 0; i < s.size(); ++i)
        if (i != 580) CHECK(std::abs(s[i]) < 1e-4f);
    // 左右で同じ音を入れても、広がり 100% なら左右が違う音になる。
    auto wide = Make("chorus", sr, 2, {{"spread", 100.f}});
    std::vector<float> w = Sine(440, 0.5, sr, 9600, 2);
    Run(*wide, w, 2);
    double diff = 0;
    for (int f = 2400; f < 9600; ++f) diff += std::abs(w[static_cast<size_t>(f * 2)] - w[static_cast<size_t>(f * 2 + 1)]);
    CHECK(diff / 7200 > 0.01);
}

RM_TEST(AudioColor_FlangerAndPhaserNotches) {
    // フランジャー: 遅れ 1 ms・揺れなし・量 50%: 500 Hz (半周期 = 1 ms) が消え、1000 Hz は残る (重なって大きく)。
    const std::initializer_list<std::pair<std::string_view, float>> flat = {{"depth", 0.f}, {"delay", 1.f}, {"feedback", 0.f}, {"mix", 50.f}};
    CHECK(SineGainDb("flanger", 500, flat) < -30);
    CHECK(std::abs(SineGainDb("flanger", 1000, flat)) < 0.5);
    // くり返しで溝の間の山が高くなる。
    CHECK(SineGainDb("flanger", 1000, {{"depth", 0.f}, {"delay", 1.f}, {"feedback", 70.f}, {"mix", 50.f}}) > 3);
    // フェイザー: 4 段・揺れなし・真ん中 1000 Hz: 各段が -45 度 (約 414 Hz) と -135 度 (約 2414 Hz) で溝、1000 Hz は 1 周して残る。
    const std::initializer_list<std::pair<std::string_view, float>> still = {{"stages", 1.f}, {"center", 1000.f}, {"depth", 0.f}, {"feedback", 0.f}, {"mix", 50.f}};
    CHECK(SineGainDb("phaser", 414.6, still) < -25);
    CHECK(SineGainDb("phaser", 2412, still) < -25);
    CHECK(std::abs(SineGainDb("phaser", 1000, still)) < 0.5);
}

RM_TEST(AudioColor_TremoloDepthRateAndAutoPan) {
    const int sr = 48000, frames = sr;
    auto fx = Make("tremolo", sr, 2, {{"rate", 5.f}, {"depth", 100.f}, {"shape", 0.f}, {"spread", 100.f}});
    std::vector<float> s(static_cast<size_t>(frames * 2), 0.5f);  // 一定の音
    Run(*fx, s, 2);
    float lo = 1, hi = 0;
    for (int f = 0; f < frames; ++f) {
        lo = std::min(lo, s[static_cast<size_t>(f * 2)]);
        hi = std::max(hi, s[static_cast<size_t>(f * 2)]);
        // 左右は逆 (足すと一定): 左が上のとき右は下。
        CHECK(std::abs(s[static_cast<size_t>(f * 2)] + s[static_cast<size_t>(f * 2 + 1)] - 0.5f) < 1e-3f);
    }
    CHECK(lo < 0.001f && hi > 0.499f);
    // 5 Hz: 1 秒に 5 回、一番下を通る (下がりきる所の数)。
    int troughs = 0;
    for (int f = 1; f + 1 < frames; ++f) {
        const float a = s[static_cast<size_t>((f - 1) * 2)], b = s[static_cast<size_t>(f * 2)], c = s[static_cast<size_t>((f + 1) * 2)];
        troughs += b < a && b <= c && b < 0.01f;
    }
    CHECK(troughs == 5);
    // 深さ 50%: 0.25..0.5。
    auto half = Make("tremolo", sr, 1, {{"depth", 50.f}});
    std::vector<float> h(static_cast<size_t>(sr), 0.5f);
    Run(*half, h, 1);
    CHECK(std::abs(*std::min_element(h.begin(), h.end()) - 0.25f) < 0.002f);
}

RM_TEST(AudioColor_PanAndImager) {
    // 等しい力のバランス。
    const dsp::PanGains center = dsp::BalanceGains(0), right = dsp::BalanceGains(1), left = dsp::BalanceGains(-1);
    CHECK(std::abs(center.left - 1) < 1e-6f && std::abs(center.right - 1) < 1e-6f);
    CHECK(std::abs(right.left) < 1e-6f && std::abs(right.right - std::sqrt(2.f)) < 1e-5f);
    CHECK(std::abs(left.right) < 1e-6f && std::abs(left.left - std::sqrt(2.f)) < 1e-5f);
    const dsp::PanGains half = dsp::BalanceGains(0.5f);
    CHECK(std::abs(half.left * half.left + half.right * half.right - 2.f) < 1e-5f);
    const int sr = 48000;
    auto pan = Make("pan", sr, 2, {{"pan", -100.f}});
    std::vector<float> s(static_cast<size_t>(4800 * 2), 0.5f);
    Run(*pan, s, 2);
    CHECK(std::abs(s[s.size() - 2] - 0.5f * std::sqrt(2.f)) < 1e-4f && std::abs(s.back()) < 1e-4f);
    // 1 チャンネルのバスでは何もしない。
    auto mono = Make("pan", sr, 1, {{"pan", 100.f}});
    std::vector<float> m(480, 0.3f);
    Run(*mono, m, 1);
    CHECK(m.back() == 0.3f);

    // 広がり 0%: 左右が同じ (モノラル)。
    auto narrow = Make("imager", sr, 2, {{"width", 0.f}});
    std::vector<float> st(static_cast<size_t>(4800 * 2));
    for (int f = 0; f < 4800; ++f) {
        st[static_cast<size_t>(f * 2)] = static_cast<float>(0.5 * std::sin(kTwoPi * 440 * f / sr));
        st[static_cast<size_t>(f * 2 + 1)] = static_cast<float>(0.3 * std::sin(kTwoPi * 660 * f / sr));
    }
    std::vector<float> n = st;
    Run(*narrow, n, 2);
    for (int f = 0; f < 4800; ++f) CHECK(n[static_cast<size_t>(f * 2)] == n[static_cast<size_t>(f * 2 + 1)]);
    // 広がり 100%: 聞こえる高さの音はそのまま (横の音のごく低い所だけ 10 Hz で切る)。
    auto same = Make("imager", sr, 2, {});
    std::vector<float> keep = st;
    Run(*same, keep, 2);
    CHECK(std::abs(Db(Rms(keep, 2, 0, 2400, 4800) / Rms(st, 2, 0, 2400, 4800))) < 0.1);
    CHECK(std::abs(Db(Rms(keep, 2, 1, 2400, 4800) / Rms(st, 2, 1, 2400, 4800))) < 0.1);
    // 200 Hz より低い横の音は真ん中へ: 50 Hz の横だけの音 (左右が逆) は消え、2 kHz の横の音は残る。
    for (const auto& [freq, expectGone] : {std::pair{50.0, true}, std::pair{2000.0, false}}) {
        auto mb = Make("imager", sr, 2, {{"monoBelow", 200.f}});
        std::vector<float> side(static_cast<size_t>(9600 * 2));
        for (int f = 0; f < 9600; ++f) {
            const float x = static_cast<float>(0.5 * std::sin(kTwoPi * freq * f / sr));
            side[static_cast<size_t>(f * 2)] = x;
            side[static_cast<size_t>(f * 2 + 1)] = -x;
        }
        Run(*mb, side, 2);
        const double db = Db(Rms(side, 2, 0, 4800, 9600) / (0.5 / std::sqrt(2.0)));
        if (expectGone) CHECK(db < -20);
        else CHECK(std::abs(db) < 0.5);
    }
}
