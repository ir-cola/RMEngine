// 音の効果の計算 (plugins/rm_engine/audio/runtime/dsp/。docs/AUDIO_MIXER.md 3 章) のテスト。数の上で確かめる:
// 周波数の応答・残響の減り方・やまびこの位置・包絡線 (コンプレッサー・リミッター・ダッキング)・なめらかさ・NaN。

#include "Test.h"

#include "rm_engine/audio/runtime/Effect.h"
#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/audio/runtime/dsp/Biquad.h"
#include "rm_engine/audio/runtime/dsp/Dynamics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace rm;
using namespace rm::audio;

namespace {

constexpr double kTwoPi = 6.283185307179586;

struct FakeContext final : EffectContext {
    std::array<float, 8> levels{};
    float BusLevel(int bus) const override { return bus >= 0 && bus < 8 ? levels[static_cast<size_t>(bus)] : 0.f; }
};

// 種類の初期値に、名前で上書きした値。
std::vector<float> Values(const EffectKind& kind, std::initializer_list<std::pair<std::string_view, float>> overrides = {}) {
    std::vector<float> v;
    for (const EffectParam& p : kind.params) {
        float x = p.initial;
        for (const auto& [name, value] : overrides)
            if (name == p.name) x = value;
        v.push_back(x);
    }
    return v;
}

std::unique_ptr<Effect> Make(std::string_view id, int sampleRate, int channels,
                             std::initializer_list<std::pair<std::string_view, float>> overrides = {}) {
    const EffectKind* kind = FindBuiltinEffect(id);
    if (!kind) return nullptr;
    std::unique_ptr<Effect> fx = kind->create();
    fx->Prepare(sampleRate, channels);
    const std::vector<float> v = Values(*kind, overrides);
    fx->Set(v);
    return fx;
}

// エンジンと同じく 480 フレームずつ計算する。
void Run(Effect& fx, std::vector<float>& samples, int channels, const EffectContext& ctx, int block = 480) {
    const int frames = static_cast<int>(samples.size()) / channels;
    for (int at = 0; at < frames; at += block) {
        fx.Process(samples.data() + static_cast<size_t>(at) * static_cast<size_t>(channels), std::min(block, frames - at), ctx);
    }
}

std::vector<float> Sine(double freq, double amplitude, int sampleRate, int frames, int channels) {
    std::vector<float> s(static_cast<size_t>(frames) * static_cast<size_t>(channels));
    for (int f = 0; f < frames; ++f)
        for (int c = 0; c < channels; ++c)
            s[static_cast<size_t>(f * channels + c)] = static_cast<float>(amplitude * std::sin(kTwoPi * freq * f / sampleRate));
    return s;
}

// チャンネル 0 の [from, to) フレームの RMS。
double Rms(const std::vector<float>& s, int channels, int from, int to) {
    double sum = 0;
    for (int f = from; f < to; ++f) sum += static_cast<double>(s[static_cast<size_t>(f * channels)]) * s[static_cast<size_t>(f * channels)];
    return std::sqrt(sum / std::max(1, to - from));
}

double Db(double ratio) { return 20.0 * std::log10(std::max(ratio, 1e-12)); }

// 正弦波を通したときの大きさの変化 (dB。始めの 0.1 秒は落ち着くのを待つ)。
double SineGainDb(std::string_view id, double freq, std::initializer_list<std::pair<std::string_view, float>> overrides) {
    const int sr = 48000, frames = 9600;
    auto fx = Make(id, sr, 1, overrides);
    std::vector<float> s = Sine(freq, 0.25, sr, frames, 1);
    FakeContext ctx;
    Run(*fx, s, 1, ctx);
    return Db(Rms(s, 1, 4800, frames) / (0.25 / std::sqrt(2.0)));
}

uint32_t g_seed = 12345;
float Random() {  // -1..1
    g_seed = g_seed * 1664525u + 1013904223u;
    return static_cast<float>(g_seed >> 8) / static_cast<float>(1u << 23) - 1.f;
}

float MaxStep(const std::vector<float>& s, int channels) {
    float m = 0;
    for (size_t i = static_cast<size_t>(channels); i < s.size(); i += static_cast<size_t>(channels)) m = std::max(m, std::abs(s[i] - s[i - static_cast<size_t>(channels)]));
    return m;
}

}  // namespace

RM_TEST(AudioFx_BuiltinsAreWellFormed) {
    const char* ids[] = {"eq", "highpass", "lowpass", "reverb", "delay", "compressor", "limiter", "ducking",
                         // 段階 ④ 色づけ
                         "chorus", "flanger", "phaser", "tremolo", "saturator", "overdrive", "distortion", "bitcrusher", "pan", "imager",
                         "gate", "expander", "deesser", "maximizer", "pitchshift", "autotune"};
    CHECK(BuiltinEffects().size() == std::size(ids));
    for (const char* id : ids) {
        const EffectKind* k = FindBuiltinEffect(id);
        CHECK(k && k->label && k->folder && k->create && !k->params.empty());
        if (!k) continue;
        std::set<std::string_view> names;
        for (const EffectParam& p : k->params) {
            CHECK(!p.name.empty() && names.insert(p.name).second);  // 名前は重ならない
            CHECK(p.label != nullptr);
            CHECK(p.min <= p.initial && p.initial <= p.max);
            if (p.type == EffectParamType::Choice) CHECK(p.choices.size() == static_cast<size_t>(p.max) + 1 && p.min == 0);
            if (p.logScale) CHECK(p.min > 0);
        }
        CHECK(k->create() != nullptr);
    }
    CHECK(FindBuiltinEffect("nothing") == nullptr);
}

RM_TEST(AudioFx_SilenceStaysSilentAndNothingMakesNaN) {
    FakeContext ctx;
    ctx.levels[0] = 1.f;  // ダッキングの鍵 (0 番) が鳴っている
    const std::pair<int, int> layouts[] = {{48000, 2}, {44100, 1}, {96000, 6}};
    for (const EffectKind& k : BuiltinEffects()) {
        for (const auto& [sr, ch] : layouts) {
            auto fx = Make(k.id, sr, ch, {{"key", 0.f}});
            // 無音は無音のまま。
            std::vector<float> s(static_cast<size_t>(2048 * ch), 0.f);
            Run(*fx, s, ch, ctx, 256);
            float peak = 0;
            for (const float x : s) peak = std::max(peak, std::abs(x));
            CHECK(peak < 1e-6f);
            // でたらめな音 (大きい値・NaN・inf を混ぜる) でも出す音に NaN・inf は無い。
            std::vector<float> r(static_cast<size_t>(4096 * ch));
            for (float& x : r) x = Random() * 2.f;
            r[100] = std::numeric_limits<float>::quiet_NaN();
            r[777] = std::numeric_limits<float>::infinity();
            r[1500] = -1e30f;
            Run(*fx, r, ch, ctx, 333);
            bool finite = true;
            for (const float x : r) finite &= std::isfinite(x) && std::abs(x) < 1e6f;
            if (!finite) std::printf("  (%.*s %d Hz %d ch)\n", static_cast<int>(k.id.size()), k.id.data(), sr, ch);
            CHECK(finite);
            // 値を範囲の端に動かしても NaN にならない。
            std::vector<float> high;
            for (const EffectParam& p : k.params) high.push_back(p.max);
            fx->Set(high);
            Run(*fx, r, ch, ctx, 333);
            std::vector<float> low;
            for (const EffectParam& p : k.params) low.push_back(p.min);
            fx->Set(low);
            Run(*fx, r, ch, ctx, 333);
            for (const float x : r) finite &= std::isfinite(x);
            if (!finite) std::printf("  (%.*s %d Hz %d ch: 値の端)\n", static_cast<int>(k.id.size()), k.id.data(), sr, ch);
            CHECK(finite);
            CHECK(fx->Tail() >= 0);
        }
    }
}

RM_TEST(AudioFx_BiquadMagnitudeResponse) {
    using namespace rm::audio::dsp;
    const double sr = 48000;
    const BiquadCoefs lp = MakeLowpass(1000, 0.7071, sr);
    CHECK(std::abs(lp.MagnitudeDb(1000, sr) + 3.01) < 0.05);  // 切る周波数で -3 dB
    CHECK(std::abs(lp.MagnitudeDb(100, sr)) < 0.05);
    CHECK(lp.MagnitudeDb(10000, sr) < -35);
    const BiquadCoefs hp = MakeHighpass(1000, 0.7071, sr);
    CHECK(std::abs(hp.MagnitudeDb(1000, sr) + 3.01) < 0.05);
    CHECK(std::abs(hp.MagnitudeDb(10000, sr)) < 0.05);  // 高い音は通る
    CHECK(hp.MagnitudeDb(100, sr) < -35);
    const BiquadCoefs peak = MakePeak(1000, 1, 6, sr);
    CHECK(std::abs(peak.MagnitudeDb(1000, sr) - 6) < 0.01);
    CHECK(std::abs(peak.MagnitudeDb(30, sr)) < 0.2);
    const BiquadCoefs ls = MakeLowShelf(200, 6, sr);
    CHECK(std::abs(ls.MagnitudeDb(20, sr) - 6) < 0.3);
    CHECK(std::abs(ls.MagnitudeDb(200, sr) - 3) < 0.05);  // 棚の境めで半分
    CHECK(std::abs(ls.MagnitudeDb(10000, sr)) < 0.1);
    const BiquadCoefs hs = MakeHighShelf(5000, -6, sr);
    CHECK(std::abs(hs.MagnitudeDb(20000, sr) + 6) < 0.6);
    CHECK(std::abs(hs.MagnitudeDb(5000, sr) + 3) < 0.05);
    CHECK(std::abs(hs.MagnitudeDb(100, sr)) < 0.05);
}

RM_TEST(AudioFx_FilterEffectsShapeSines) {
    CHECK(std::abs(SineGainDb("lowpass", 1000, {{"freq", 1000.f}}) + 3.01) < 0.3);
    CHECK(SineGainDb("lowpass", 8000, {{"freq", 1000.f}}) < -30);
    CHECK(std::abs(SineGainDb("highpass", 8000, {{"freq", 200.f}})) < 0.2);
    CHECK(SineGainDb("highpass", 30, {{"freq", 500.f}}) < -40);
    CHECK(std::abs(SineGainDb("eq", 1000, {{"midGain", 6.f}}) - 6) < 0.3);
    CHECK(std::abs(SineGainDb("eq", 50, {{"lowGain", -12.f}}) + 12) < 0.8);
    CHECK(std::abs(SineGainDb("eq", 1000, {})) < 0.05);  // 全部 0 dB: そのまま
}

RM_TEST(AudioFx_ReverbTailDecaysPerSetting) {
    const int sr = 48000, ch = 2, frames = sr;
    FakeContext ctx;
    auto fx = Make("reverb", sr, ch, {{"mix", 100.f}, {"decay", 1.f}, {"predelay", 0.f}, {"damping", 0.f}});
    std::vector<float> s(static_cast<size_t>(frames * ch), 0.f);
    s[0] = s[1] = 1.f;  // 音 1 つ
    Run(*fx, s, ch, ctx);
    const double early = Rms(s, ch, sr / 10, sr / 5);          // 0.1〜0.2 秒
    const double late = Rms(s, ch, sr * 6 / 10, sr * 7 / 10);  // 0.6〜0.7 秒 (残る長さ 1 秒: 30 dB 下がるはず)
    CHECK(early > 1e-4);
    const double drop = Db(early / late);
    CHECK(drop > 22 && drop < 38);
    // 左右は違う響き。
    double diff = 0;
    for (int f = sr / 10; f < sr / 5; ++f) diff += std::abs(s[static_cast<size_t>(f * ch)] - s[static_cast<size_t>(f * ch + 1)]);
    CHECK(diff > 1e-3);
    CHECK(fx->Tail() >= 1.0);
    // 響きの量 0%: 元の音そのまま。
    auto dry = Make("reverb", sr, ch, {{"mix", 0.f}});
    std::vector<float> in = Sine(440, 0.5, sr, 4800, ch);
    std::vector<float> out = in;
    Run(*dry, out, ch, ctx);
    CHECK(in == out);
}

RM_TEST(AudioFx_DelayEchoAtTheRightSample) {
    const int sr = 48000, frames = sr / 2;
    FakeContext ctx;
    auto fx = Make("delay", sr, 1, {{"time", 100.f}, {"feedback", 50.f}, {"mix", 100.f}, {"damping", 0.f}});
    std::vector<float> s(static_cast<size_t>(frames), 0.f);
    s[0] = 1.f;
    Run(*fx, s, 1, ctx);
    CHECK(std::abs(s[0]) < 1e-6f);           // 量 100%: 元の音は無い
    CHECK(std::abs(s[4800] - 1.f) < 1e-5f);  // 100 ms 後にやまびこ
    CHECK(std::abs(s[4799]) < 1e-5f && std::abs(s[4801]) < 1e-5f);
    CHECK(std::abs(s[9600] - 0.5f) < 1e-5f);  // くり返し 50%: 次は半分
    CHECK(std::abs(s[14400] - 0.25f) < 1e-5f);
    CHECK(std::abs(fx->Tail() - 0.1 * (1 + std::log(0.001) / std::log(0.5))) < 1e-3);
}

RM_TEST(AudioFx_CompressorStaticCurveAndGain) {
    using rm::audio::dsp::CompressorCurveDb;
    CHECK(std::abs(CompressorCurveDb(-6, -18, 4, 0) + 15) < 1e-4f);    // 12 dB の超え → 3 dB
    CHECK(std::abs(CompressorCurveDb(-30, -18, 4, 0) + 30) < 1e-4f);   // しきい値より下はそのまま
    CHECK(std::abs(CompressorCurveDb(-18, -18, 4, 6) + 18.5625f) < 1e-4f);  // ひざの真ん中
    CHECK(std::abs(CompressorCurveDb(-21, -18, 4, 6) + 21) < 1e-4f);   // ひざの下の端はつながる
    CHECK(std::abs(CompressorCurveDb(-15, -18, 4, 6) + 17.25f) < 1e-4f);  // ひざの上の端はつながる
    const int sr = 48000;
    FakeContext ctx;
    auto fx = Make("compressor", sr, 2, {{"threshold", -18.f}, {"ratio", 4.f}, {"knee", 0.f}, {"attack", 1.f}, {"release", 50.f}});
    std::vector<float> s(static_cast<size_t>(sr / 5 * 2), 0.5f);  // -6 dB
    Run(*fx, s, 2, ctx);
    const float expect = DbToGain(-18 + (GainToDb(0.5f) + 18) / 4);
    CHECK(std::abs(s.back() - expect) < expect * 0.01f);
    // 小さい音はそのまま。
    std::vector<float> q(static_cast<size_t>(sr * 2), 0.01f);  // 1 秒 (前の縮めから戻りきる)
    Run(*fx, q, 2, ctx);
    CHECK(std::abs(q.back() - 0.01f) < 1e-4f);
}

RM_TEST(AudioFx_LimiterNeverAboveCeiling) {
    const int sr = 48000, ch = 2;
    FakeContext ctx;
    auto fx = Make("limiter", sr, ch, {{"ceiling", -6.f}, {"release", 50.f}});
    const float ceiling = DbToGain(-6.f);
    std::vector<float> s = Sine(1000, 4.0, sr, sr / 5, ch);  // +12 dB の正弦波
    for (int i = 0; i < 40; ++i) {                           // ところどころに大きな 1 発
        Random();
        const size_t at = static_cast<size_t>(((g_seed >> 8) % static_cast<uint32_t>(sr / 5)) * ch);
        s[at] = 10.f;
        s[at + 1] = -8.f;
    }
    Run(*fx, s, ch, ctx, 441);
    float peak = 0;
    int atCeiling = 0;
    for (const float x : s) {
        peak = std::max(peak, std::abs(x));
        atCeiling += std::abs(x) >= ceiling * 0.999f;
    }
    CHECK(peak <= ceiling + 1e-6f);
    CHECK(peak > ceiling * 0.9f);  // 下げすぎない
    CHECK(atCeiling < static_cast<int>(s.size()) / 10);  // 上を切りそろえた (割れた) 形ではない
    // 先読みの分 (5 ms) 遅れて出る。小さい音はそのまま。
    fx->Reset();
    std::vector<float> one(static_cast<size_t>(1000 * ch), 0.f);
    one[0] = 0.25f;
    Run(*fx, one, ch, ctx);
    const size_t lag = static_cast<size_t>(std::lround(dsp::kLimiterLookahead * sr)) * ch;
    CHECK(std::abs(one[lag] - 0.25f) < 1e-6f && one[0] == 0.f);
}

RM_TEST(AudioFx_DuckingFollowsTheKeyBus) {
    const int sr = 48000;
    FakeContext ctx;
    auto fx = Make("ducking", sr, 1, {{"key", 3.f}, {"depth", 12.f}, {"threshold", -30.f}, {"attack", 10.f}, {"release", 100.f}});
    ctx.levels[3] = 1.f;  // 鍵のバスが鳴っている
    std::vector<float> s(static_cast<size_t>(sr / 5), 0.5f);
    Run(*fx, s, 1, ctx);
    CHECK(std::abs(s.back() - 0.5f * DbToGain(-12)) < 0.005f);
    ctx.levels[3] = 0.001f;  // しきい値 (-30 dB) より小さい
    std::vector<float> back(static_cast<size_t>(sr), 0.5f);
    Run(*fx, back, 1, ctx);
    CHECK(std::abs(back.back() - 0.5f) < 1e-4f);
    // 鍵が無い (-1): 下げない。
    auto none = Make("ducking", sr, 1, {});
    ctx.levels[0] = 1.f;
    std::vector<float> n(static_cast<size_t>(4800), 0.5f);
    Run(*none, n, 1, ctx);
    CHECK(n.back() == 0.5f);
}

RM_TEST(AudioFx_ParameterChangesAreSmooth) {
    const int sr = 48000;
    FakeContext ctx;
    // ディレイの量を 0% → 100% に: 半周期遅れのやまびこへ一気に替わると 1 近く跳ぶ。
    {
        const EffectKind& k = *FindBuiltinEffect("delay");
        auto fx = Make("delay", sr, 1, {{"time", 5.f}, {"mix", 0.f}, {"feedback", 0.f}});
        std::vector<float> s = Sine(100, 0.5, sr, sr / 10, 1);
        std::vector<float> a(s.begin(), s.begin() + sr / 20), b(s.begin() + sr / 20, s.end());
        Run(*fx, a, 1, ctx);
        fx->Set(Values(k, {{"time", 5.f}, {"mix", 100.f}, {"feedback", 0.f}}));
        Run(*fx, b, 1, ctx);
        a.insert(a.end(), b.begin(), b.end());
        CHECK(MaxStep(a, 1) < 0.05f);
    }
    // コンプレッサーの後で足す 0 → 24 dB (しきい値より小さい音): 0.05 から 0.8 へ一気に跳ばない。
    {
        const EffectKind& k = *FindBuiltinEffect("compressor");
        auto fx = Make("compressor", sr, 1, {});
        std::vector<float> a(4800, 0.05f), b(4800, 0.05f);
        Run(*fx, a, 1, ctx);
        fx->Set(Values(k, {{"makeup", 24.f}}));
        Run(*fx, b, 1, ctx);
        a.insert(a.end(), b.begin(), b.end());
        CHECK(MaxStep(a, 1) < 0.05f);
        CHECK(std::abs(a.back() - 0.05f * DbToGain(24)) < 0.005f);
    }
    // イコライザーの低い音 0 → +24 dB (一定の音)。
    {
        const EffectKind& k = *FindBuiltinEffect("eq");
        auto fx = Make("eq", sr, 1, {});
        std::vector<float> a(4800, 0.1f), b(9600, 0.1f);
        Run(*fx, a, 1, ctx);
        fx->Set(Values(k, {{"lowGain", 24.f}}));
        Run(*fx, b, 1, ctx);
        a.insert(a.end(), b.begin(), b.end());
        CHECK(MaxStep(a, 1) < 0.05f);
        CHECK(std::abs(a.back() - 0.1f * DbToGain(24)) < 0.02f);
    }
}

RM_TEST(AudioFx_ResetClearsTails) {
    const int sr = 48000;
    FakeContext ctx;
    for (const char* id : {"reverb", "delay", "lowpass", "eq", "limiter"}) {
        auto fx = Make(id, sr, 2, {{"mix", 100.f}, {"time", 10.f}, {"lowGain", 12.f}});
        std::vector<float> s(2000, 0.f);
        s[0] = s[1] = 1.f;
        Run(*fx, s, 2, ctx);
        fx->Reset();
        std::vector<float> after(static_cast<size_t>(sr), 0.f);
        Run(*fx, after, 2, ctx);
        bool silent = true;
        for (const float x : after) silent &= x == 0.f;
        CHECK(silent);
    }
}
