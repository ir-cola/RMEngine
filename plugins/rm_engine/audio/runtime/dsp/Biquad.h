#pragma once
// 音 - 双二次フィルター (biquad。docs/AUDIO_MIXER.md 3 章)。係数は RBJ の式 (Robert Bristow-Johnson
// "Audio EQ Cookbook")。イコライザー・ハイパス・ローパスが使う。
//
//   BiquadCoefs  係数 (a0 で割った 5 つ)。Make* が周波数・Q・dB から作る。MagnitudeDb はその周波数での大きさの変化
//   BiquadState  1 チャンネルの記憶 (転置直接形 II: 2 つ)

#include <cmath>

namespace rm::audio::dsp {

struct BiquadCoefs {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;  // 素通し

    // 周波数 `freq` Hz での大きさの変化 (dB)。
    double MagnitudeDb(double freq, double sampleRate) const;
};

// 周波数は 10 Hz〜ナイキストの 0.49 倍、Q は 0.05〜50 に収める。
BiquadCoefs MakeLowpass(double freq, double q, double sampleRate);
BiquadCoefs MakeHighpass(double freq, double q, double sampleRate);
BiquadCoefs MakePeak(double freq, double q, double gainDb, double sampleRate);      // 山 (中の音)
BiquadCoefs MakeLowShelf(double freq, double gainDb, double sampleRate);            // 低い音の棚 (傾き S = 1)
BiquadCoefs MakeHighShelf(double freq, double gainDb, double sampleRate);           // 高い音の棚 (傾き S = 1)

struct BiquadState {
    double z1 = 0, z2 = 0;

    float Process(const BiquadCoefs& c, float in) {
        const double x = in;
        const double y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        return static_cast<float>(y);
    }
    // ブロックの終わりに: 尾が消えたあとの非正規化数を 0 に。
    void Flush() {
        if (std::abs(z1) < 1e-25) z1 = 0;
        if (std::abs(z2) < 1e-25) z2 = 0;
    }
};

}  // namespace rm::audio::dsp
