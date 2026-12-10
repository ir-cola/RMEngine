#include "rm_engine/audio/runtime/dsp/Fft.h"

#include <cmath>
#include <utility>

namespace rm::audio::dsp {

void Fft::Prepare(int size) {
    int n = 2;
    while (n < size) n *= 2;
    size_ = n;
    twiddle_.resize(static_cast<size_t>(n / 2));
    for (int k = 0; k < n / 2; ++k) {
        const double a = -2.0 * 3.14159265358979323846 * k / n;
        twiddle_[static_cast<size_t>(k)] = {static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a))};
    }
    reversed_.resize(static_cast<size_t>(n));
    int bits = 0;
    while ((1 << bits) < n) ++bits;
    for (int i = 0; i < n; ++i) {
        int r = 0;
        for (int b = 0; b < bits; ++b) r |= ((i >> b) & 1) << (bits - 1 - b);
        reversed_[static_cast<size_t>(i)] = r;
    }
}

void Fft::Transform(std::complex<float>* data, bool inverse) const {
    const int n = size_;
    if (n < 2 || !data) return;
    for (int i = 0; i < n; ++i) {
        const int r = reversed_[static_cast<size_t>(i)];
        if (r > i) std::swap(data[i], data[r]);
    }
    for (int len = 2; len <= n; len *= 2) {
        const int half = len / 2, stride = n / len;
        for (int start = 0; start < n; start += len) {
            for (int k = 0; k < half; ++k) {
                std::complex<float> w = twiddle_[static_cast<size_t>(k * stride)];
                if (inverse) w = std::conj(w);
                const std::complex<float> a = data[start + k], b = data[start + k + half] * w;
                data[start + k] = a + b;
                data[start + k + half] = a - b;
            }
        }
    }
    if (inverse) {
        const float scale = 1.f / static_cast<float>(n);
        for (int i = 0; i < n; ++i) data[i] *= scale;
    }
}

}  // namespace rm::audio::dsp
