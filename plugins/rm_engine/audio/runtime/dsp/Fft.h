#pragma once
// 音 - 高速フーリエ変換 (FFT。docs/AUDIO_MIXER.md 12 章)。音を周波数ごとの成分 (複素数) に分け、また戻す。
// ピッチシフター (位相ボコーダー) が使う。2 の累乗の長さの基数 2 (クーリー・テューキー)。回転の係数とビットを
// 逆にした並びは Prepare で 1 回だけ作る (音のスレッドでメモリを取らない)。

#include <complex>
#include <vector>

namespace rm::audio::dsp {

class Fft {
public:
    // 長さ `size` (2 の累乗、2 以上) の用意。
    void Prepare(int size);
    int Size() const { return size_; }
    // その場で変換する。inverse = false: 時間 → 周波数 (Σ x e^{−2πikn/N})、true: 周波数 → 時間 (1/N を掛けて戻す)。
    void Transform(std::complex<float>* data, bool inverse) const;

private:
    int size_ = 0;
    std::vector<std::complex<float>> twiddle_;  // e^{−2πik/N}、k = 0 .. N/2 − 1
    std::vector<int> reversed_;                 // ビットを逆にした番号
};

}  // namespace rm::audio::dsp
