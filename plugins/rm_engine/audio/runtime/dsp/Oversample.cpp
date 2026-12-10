#include "rm_engine/audio/runtime/dsp/Oversample.h"

#include <cmath>

namespace rm::audio::dsp {

namespace {

// 0 次の第 1 種変形ベッセル関数 (カイザー窓の式に使う。級数を足す)。
double BesselI0(double x) {
    double sum = 1, term = 1;
    const double q = x * x * 0.25;
    for (int k = 1; k < 64; ++k) {
        term *= q / (static_cast<double>(k) * k);
        sum += term;
        if (term < sum * 1e-17) break;
    }
    return sum;
}

std::array<float, Oversampler4::kTaps> MakeKernel() {
    constexpr int n = 129, center = 64;
    constexpr double cutoff = 0.125;  // 4 倍の細かさで、元のナイキスト (1 周 = 1 サンプル)
    constexpr double beta = 9.0;      // 止める側 約 -90 dB
    std::array<double, n> h{};
    double sum = 0;
    for (int j = 0; j < n; ++j) {
        const double t = j - center;
        const double sinc = t == 0 ? 2 * cutoff : std::sin(2 * kPi * cutoff * t) / (kPi * t);
        const double r = t / center;
        h[static_cast<size_t>(j)] = sinc * BesselI0(beta * std::sqrt(std::max(0.0, 1 - r * r))) / BesselI0(beta);
        sum += h[static_cast<size_t>(j)];
    }
    std::array<float, Oversampler4::kTaps> out{};
    for (int j = 0; j < n; ++j) out[static_cast<size_t>(j)] = static_cast<float>(h[static_cast<size_t>(j)] / sum);
    return out;
}

}  // namespace

const std::array<float, Oversampler4::kTaps>& Oversampler4::Kernel() {
    static const std::array<float, kTaps> kKernel = MakeKernel();
    return kKernel;
}

void Oversampler4::Prepare(int channels) {
    channels_.assign(static_cast<size_t>(std::clamp(channels, 1, kMaxChannels)), Channel{});
}

void Oversampler4::Reset() {
    for (Channel& ch : channels_) ch = Channel{};
}

void Oversampler4::Up(int c, float x, float* out) {
    Channel& ch = channels_[static_cast<size_t>(c)];
    ch.upPos = (ch.upPos + 1) % kPhaseTaps;
    ch.upHistory[static_cast<size_t>(ch.upPos)] = ch.upHistory[static_cast<size_t>(ch.upPos + kPhaseTaps)] = x;
    // 0 を 3 つはさんで 4 倍に増やした列をフィルターに通す = 位相ごとに 4 つおきの係数を掛ける (多相)。
    const float* newest = ch.upHistory.data() + ch.upPos + kPhaseTaps;
    const std::array<float, kTaps>& h = Kernel();
    for (int p = 0; p < kOversample; ++p) {
        float acc = 0;
        for (int i = 0; i < kPhaseTaps; ++i) acc += h[static_cast<size_t>(i * kOversample + p)] * newest[-i];
        out[p] = Undenormal(acc * static_cast<float>(kOversample));
    }
}

float Oversampler4::Down(int c, const float* in) {
    Channel& ch = channels_[static_cast<size_t>(c)];
    for (int p = 0; p < kOversample; ++p) {
        ch.downPos = (ch.downPos + 1) % kTaps;
        ch.downHistory[static_cast<size_t>(ch.downPos)] = ch.downHistory[static_cast<size_t>(ch.downPos + kTaps)] = in[p];
    }
    // 4 つのうち最初の 1 つの所の出力 (増やす・戻すの遅れが合わせて 4 倍の 128 = 元の 32 ちょうどになる)。
    const float* first = ch.downHistory.data() + ch.downPos + kTaps - (kOversample - 1);
    const std::array<float, kTaps>& h = Kernel();
    float acc = 0;
    for (int j = 0; j < 129; ++j) acc += h[static_cast<size_t>(j)] * first[-j];
    return Undenormal(acc);
}

}  // namespace rm::audio::dsp
