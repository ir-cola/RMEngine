#include "rm_engine/audio/runtime/dsp/Biquad.h"

#include "rm_engine/audio/runtime/dsp/DspCommon.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace rm::audio::dsp {

namespace {

struct Angle {
    double cosw, sinw;
};

Angle AngleOf(double freq, double sampleRate) {
    const double sr = sampleRate > 0 ? sampleRate : 48000.0;
    const double f = std::clamp(freq, 10.0, sr * 0.49);
    const double w0 = 2.0 * kPi * f / sr;
    return {std::cos(w0), std::sin(w0)};
}

double ClampQ(double q) { return std::isfinite(q) ? std::clamp(q, 0.05, 50.0) : 0.7071; }
double ClampDb(double db) { return std::isfinite(db) ? std::clamp(db, -60.0, 60.0) : 0.0; }

BiquadCoefs Normalize(double b0, double b1, double b2, double a0, double a1, double a2) {
    BiquadCoefs c;
    c.b0 = b0 / a0;
    c.b1 = b1 / a0;
    c.b2 = b2 / a0;
    c.a1 = a1 / a0;
    c.a2 = a2 / a0;
    return c;
}

}  // namespace

double BiquadCoefs::MagnitudeDb(double freq, double sampleRate) const {
    const double w = 2.0 * kPi * freq / sampleRate;
    const std::complex<double> z1 = std::polar(1.0, -w);  // z^-1
    const std::complex<double> z2 = z1 * z1;
    const std::complex<double> h = (b0 + b1 * z1 + b2 * z2) / (1.0 + a1 * z1 + a2 * z2);
    return 20.0 * std::log10(std::max(std::abs(h), 1e-12));
}

BiquadCoefs MakeLowpass(double freq, double q, double sampleRate) {
    const Angle a = AngleOf(freq, sampleRate);
    const double alpha = a.sinw / (2.0 * ClampQ(q));
    return Normalize((1 - a.cosw) / 2, 1 - a.cosw, (1 - a.cosw) / 2, 1 + alpha, -2 * a.cosw, 1 - alpha);
}

BiquadCoefs MakeHighpass(double freq, double q, double sampleRate) {
    const Angle a = AngleOf(freq, sampleRate);
    const double alpha = a.sinw / (2.0 * ClampQ(q));
    return Normalize((1 + a.cosw) / 2, -(1 + a.cosw), (1 + a.cosw) / 2, 1 + alpha, -2 * a.cosw, 1 - alpha);
}

BiquadCoefs MakePeak(double freq, double q, double gainDb, double sampleRate) {
    const Angle a = AngleOf(freq, sampleRate);
    const double alpha = a.sinw / (2.0 * ClampQ(q));
    const double A = std::pow(10.0, ClampDb(gainDb) / 40.0);
    return Normalize(1 + alpha * A, -2 * a.cosw, 1 - alpha * A, 1 + alpha / A, -2 * a.cosw, 1 - alpha / A);
}

BiquadCoefs MakeLowShelf(double freq, double gainDb, double sampleRate) {
    const Angle a = AngleOf(freq, sampleRate);
    const double A = std::pow(10.0, ClampDb(gainDb) / 40.0);
    const double beta = 2.0 * std::sqrt(A) * (a.sinw / 2.0 * std::sqrt(2.0));  // 傾き S = 1: alpha = sin/2 * √2
    return Normalize(A * ((A + 1) - (A - 1) * a.cosw + beta), 2 * A * ((A - 1) - (A + 1) * a.cosw),
                     A * ((A + 1) - (A - 1) * a.cosw - beta), (A + 1) + (A - 1) * a.cosw + beta,
                     -2 * ((A - 1) + (A + 1) * a.cosw), (A + 1) + (A - 1) * a.cosw - beta);
}

BiquadCoefs MakeHighShelf(double freq, double gainDb, double sampleRate) {
    const Angle a = AngleOf(freq, sampleRate);
    const double A = std::pow(10.0, ClampDb(gainDb) / 40.0);
    const double beta = 2.0 * std::sqrt(A) * (a.sinw / 2.0 * std::sqrt(2.0));
    return Normalize(A * ((A + 1) + (A - 1) * a.cosw + beta), -2 * A * ((A - 1) + (A + 1) * a.cosw),
                     A * ((A + 1) + (A - 1) * a.cosw - beta), (A + 1) - (A - 1) * a.cosw + beta,
                     2 * ((A - 1) - (A + 1) * a.cosw), (A + 1) - (A - 1) * a.cosw - beta);
}

}  // namespace rm::audio::dsp
