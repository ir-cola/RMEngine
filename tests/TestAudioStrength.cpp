// 音の効果 段階 ⑤ 音の強さ (docs/AUDIO_MIXER.md 11 章) のテスト: ノイズゲート (開く・保つ・閉じる・鍵のバス)・
// エキスパンダー (曲線と下げる量)・ディエッサー (高い音だけ下げる)・マキシマイザー (持ち上げて上限を超えない)。
// 無音・NaN・値の端は TestAudioEffects.cpp (組み込みを全部回す) が見る。

#include "Test.h"

#include "rm_engine/audio/runtime/Effect.h"
#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/audio/runtime/dsp/Gate.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

using namespace rm;
using namespace rm::audio;

namespace {

constexpr double kTwoPi = 6.283185307179586;

struct KeyContext final : EffectContext {
    std::array<float, 8> levels{};
    float BusLevel(int bus) const override { return bus >= 0 && bus < 8 ? levels[static_cast<size_t>(bus)] : 0.f; }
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

void Run(Effect& fx, std::vector<float>& samples, int channels, const EffectContext& ctx, int block = 480) {
    const int frames = static_cast<int>(samples.size()) / channels;
    for (int at = 0; at < frames; at += block)
        fx.Process(samples.data() + static_cast<size_t>(at) * static_cast<size_t>(channels), std::min(block, frames - at), ctx);
}

std::vector<float> Sine(double freq, double amplitude, int sampleRate, int frames) {
    std::vector<float> s(static_cast<size_t>(frames));
    for (int f = 0; f < frames; ++f) s[static_cast<size_t>(f)] = static_cast<float>(amplitude * std::sin(kTwoPi * freq * f / sampleRate));
    return s;
}

double Rms(const std::vector<float>& s, int from, int to) {
    double sum = 0;
    for (int f = from; f < to; ++f) sum += static_cast<double>(s[static_cast<size_t>(f)]) * s[static_cast<size_t>(f)];
    return std::sqrt(sum / std::max(1, to - from));
}

double Db(double ratio) { return 20.0 * std::log10(std::max(ratio, 1e-12)); }

}  // namespace

RM_TEST(AudioStrength_GateOpensHoldsAndCloses) {
    const int sr = 48000;
    KeyContext ctx;
    auto fx = Make("gate", sr, 1, {{"threshold", -30.f}, {"range", 60.f}, {"attack", 1.f}, {"hold", 50.f}, {"release", 20.f}});
    // 大きい音 (-6 dB) 0.2 秒 → 小さい音 (-46 dB) 0.5 秒。
    std::vector<float> loud = Sine(1000, 0.5, sr, sr / 5), quiet = Sine(1000, 0.005, sr, sr / 2);
    std::vector<float> s = loud;
    s.insert(s.end(), quiet.begin(), quiet.end());
    Run(*fx, s, 1, ctx);
    const int cut = sr / 5;
    CHECK(std::abs(Db(Rms(s, cut / 2, cut) / Rms(loud, cut / 2, cut))) < 0.1);  // 開いている: そのまま
    // 保つ時間 (50 ms) の間は、まだ下げない。
    CHECK(std::abs(Db(Rms(s, cut + sr / 100, cut + sr / 40) / (0.005 / std::sqrt(2.0)))) < 1.0);
    // 閉じたら下げる量 (60 dB) だけ下がる。
    CHECK(Db(Rms(s, cut + sr / 4, cut + sr / 2) / (0.005 / std::sqrt(2.0))) < -55);
    // 鍵のバス: 自分の音が大きくても、鍵が鳴っていなければ閉じる。鳴れば開く。
    auto keyed = Make("gate", sr, 1, {{"key", 2.f}, {"threshold", -30.f}, {"range", 40.f}, {"hold", 0.f}, {"release", 10.f}});
    ctx.levels[2] = 0.f;
    std::vector<float> k = Sine(1000, 0.5, sr, sr / 5);
    Run(*keyed, k, 1, ctx);
    CHECK(Db(Rms(k, sr / 10, sr / 5) / (0.5 / std::sqrt(2.0))) < -35);
    ctx.levels[2] = 0.5f;
    std::vector<float> k2 = Sine(1000, 0.5, sr, sr / 5);
    Run(*keyed, k2, 1, ctx);
    CHECK(std::abs(Db(Rms(k2, sr / 10, sr / 5) / (0.5 / std::sqrt(2.0)))) < 0.1);
}

RM_TEST(AudioStrength_ExpanderCurveAndRange) {
    using dsp::ExpanderReductionDb;
    CHECK(ExpanderReductionDb(-30, -40, 2, 40) == 0.f);  // しきい値より上: そのまま
    CHECK(std::abs(ExpanderReductionDb(-50, -40, 2, 40) + 10) < 1e-5f);   // 10 dB 下 × (2 − 1)
    CHECK(std::abs(ExpanderReductionDb(-50, -40, 4, 40) + 30) < 1e-5f);   // × (4 − 1)
    CHECK(std::abs(ExpanderReductionDb(-90, -40, 4, 40) + 40) < 1e-5f);   // 下げる量で止まる
    CHECK(ExpanderReductionDb(-50, -40, 1, 40) == 0.f);                    // 比 1: 何もしない
    const int sr = 48000;
    KeyContext ctx;
    auto fx = Make("expander", sr, 1, {{"threshold", -40.f}, {"ratio", 2.f}, {"range", 40.f}, {"attack", 1.f}, {"release", 10.f}});
    // ピーク -50 dB の音: 10 dB 下げる。
    const double amp = std::pow(10.0, -50.0 / 20.0);
    std::vector<float> s = Sine(500, amp, sr, sr / 2);
    Run(*fx, s, 1, ctx);
    CHECK(std::abs(Db(Rms(s, sr / 4, sr / 2) / (amp / std::sqrt(2.0))) + 10) < 0.6);
    // 大きい音はそのまま。
    auto loud = Make("expander", sr, 1, {});
    std::vector<float> l = Sine(500, 0.5, sr, sr / 4);
    Run(*loud, l, 1, ctx);
    CHECK(std::abs(Db(Rms(l, sr / 8, sr / 4) / (0.5 / std::sqrt(2.0)))) < 0.05);
}

RM_TEST(AudioStrength_DeesserOnlyTouchesHighs) {
    const int sr = 48000;
    KeyContext ctx;
    const std::initializer_list<std::pair<std::string_view, float>> set = {{"freq", 5000.f}, {"threshold", -30.f}, {"range", 12.f}};
    // 大きな 9 kHz (サの音): 下がる (下げる量の上限 12 dB まで)。
    auto fx = Make("deesser", sr, 1, set);
    std::vector<float> s = Sine(9000, 0.5, sr, sr / 4);
    Run(*fx, s, 1, ctx);
    const double drop = Db(Rms(s, sr / 8, sr / 4) / (0.5 / std::sqrt(2.0)));
    CHECK(drop < -6 && drop > -12.5);
    // 大きな 300 Hz (声の低い所): ほぼそのまま。
    auto low = Make("deesser", sr, 1, set);
    std::vector<float> l = Sine(300, 0.5, sr, sr / 4);
    Run(*low, l, 1, ctx);
    CHECK(std::abs(Db(Rms(l, sr / 8, sr / 4) / (0.5 / std::sqrt(2.0)))) < 0.3);
    // 小さい 9 kHz: しきい値より下なので、元の音そのまま (分けて足すと元に戻る)。
    auto quiet = Make("deesser", sr, 1, set);
    std::vector<float> q = Sine(9000, 0.005, sr, sr / 8), in = q;
    Run(*quiet, q, 1, ctx);
    for (size_t i = 0; i < q.size(); ++i) CHECK(std::abs(q[i] - in[i]) < 1e-6f);
}

RM_TEST(AudioStrength_MaximizerLiftsButNeverPassesTheCeiling) {
    const int sr = 48000;
    KeyContext ctx;
    auto fx = Make("maximizer", sr, 2, {{"gain", 12.f}, {"ceiling", -1.f}, {"release", 50.f}});
    const float ceiling = DbToGain(-1.f);
    // -12 dB の音の上に、ところどころ 0 dB の山。
    std::vector<float> s(static_cast<size_t>(sr * 2));
    for (int f = 0; f < sr; ++f) {
        const float x = static_cast<float>(0.25 * std::sin(kTwoPi * 220 * f / sr) * ((f / 2400) % 7 == 0 ? 4.0 : 1.0));
        s[static_cast<size_t>(f * 2)] = s[static_cast<size_t>(f * 2 + 1)] = x;
    }
    std::vector<float> in = s;
    Run(*fx, s, 2, ctx, 441);
    float peak = 0;
    for (const float x : s) peak = std::max(peak, std::abs(x));
    CHECK(peak <= ceiling + 1e-6f);
    CHECK(peak > ceiling * 0.9f);
    // 全体は大きくなる (持ち上げた。山は 50 ms ごとで、遅い段の戻りが長いと山の後もしばらく下がったままなので短く)。
    double before = 0, after = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        before += static_cast<double>(in[i]) * in[i];
        after += static_cast<double>(s[i]) * s[i];
    }
    CHECK(Db(std::sqrt(after / before)) > 4);
    // 小さい音は持ち上げる量だけ大きくなる (先読みの分遅れて)。
    auto small = Make("maximizer", sr, 1, {{"gain", 6.f}, {"ceiling", -1.f}});
    std::vector<float> q = Sine(440, 0.05, sr, sr / 4);
    Run(*small, q, 1, ctx);
    CHECK(std::abs(Db(Rms(q, sr / 8, sr / 4) / (0.05 / std::sqrt(2.0))) - 6) < 0.1);
}
