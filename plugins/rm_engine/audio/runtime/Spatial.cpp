#include "rm_engine/audio/runtime/Spatial.h"

#include "rm_engine/audio/runtime/Sound.h"

#include <algorithm>
#include <cmath>

namespace rm::audio {

namespace {

float Clean(float v, float fallback) { return std::isfinite(v) ? v : fallback; }

float LogLerp(float a, float b, float t) {  // a..b を対数で (どちらも正)
    return a * std::pow(b / a, t);
}

}  // namespace

float RolloffGain(Rolloff rolloff, float d, float minD, float maxD, std::span<const CurvePoint> curve) {
    d = std::max(0.f, Clean(d, 0.f));
    minD = std::max(Clean(minD, 1.f), 0.001f);
    maxD = std::max(Clean(maxD, 30.f), minD);
    switch (rolloff) {
        case Rolloff::None: return 1.f;
        case Rolloff::Linear:
            if (d <= minD) return 1.f;
            if (d >= maxD) return 0.f;
            return std::clamp((maxD - d) / (maxD - minD), 0.f, 1.f);
        case Rolloff::Logarithmic:
            if (d <= minD) return 1.f;
            if (d >= maxD || maxD <= minD) return 0.f;
            return std::clamp(1.f - std::log(d / minD) / std::log(maxD / minD), 0.f, 1.f);
        case Rolloff::Custom: {
            if (curve.empty()) break;
            std::vector<CurvePoint> pts(curve.begin(), curve.end());
            std::stable_sort(pts.begin(), pts.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.distance < b.distance; });
            const float x = d / maxD;
            if (x <= pts.front().distance) return std::clamp(Clean(pts.front().volume, 1.f), 0.f, 1.f);
            for (size_t i = 1; i < pts.size(); ++i) {
                if (x <= pts[i].distance) {
                    const CurvePoint& a = pts[i - 1];
                    const CurvePoint& b = pts[i];
                    const float span = b.distance - a.distance;
                    const float t = span > 0 ? (x - a.distance) / span : 1.f;
                    return std::clamp(Clean(a.volume + (b.volume - a.volume) * t, 0.f), 0.f, 1.f);
                }
            }
            return std::clamp(Clean(pts.back().volume, 0.f), 0.f, 1.f);
        }
        case Rolloff::Inverse: break;
    }
    return DistanceGain(d, minD, maxD);
}

std::vector<CurvePoint> DefaultCurve(float minDistance, float maxDistance) {
    const float maxD = std::max(Clean(maxDistance, 30.f), 0.001f);
    std::vector<CurvePoint> pts;
    for (const float x : {0.f, 0.1f, 0.25f, 0.5f, 1.f}) {
        pts.push_back({x, DistanceGain(x * maxD, minDistance, maxD)});
    }
    return pts;
}

float AirCutoffHz(float distance, float maxDistance, float amount) {
    if (!(amount > 0) || !(maxDistance > 0)) return kOpenHz;
    const float t = std::clamp(Clean(distance, 0.f) / maxDistance, 0.f, 1.f) * std::min(amount, 1.f);
    return LogLerp(kOpenHz, kAirFarHz, t);
}

float DopplerRatio(Vec3 sp, Vec3 sv, Vec3 lp, Vec3 lv, float scale, float c) {
    if (!(scale > 0) || !(c > 0)) return 1.f;
    const Vec3 d{sp.x - lp.x, sp.y - lp.y, sp.z - lp.z};  // 聞く人 → 音源
    const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    if (!(len > 1e-4f)) return 1.f;
    const Vec3 u{d.x / len, d.y / len, d.z / len};
    // 速さは音の速さに届かないように (超えると式が壊れる)。
    const float limit = c * 0.9f;
    const float toward = std::clamp(Clean((lv.x * u.x + lv.y * u.y + lv.z * u.z) * scale, 0.f), -limit, limit);  // 聞く人が音源へ
    const float away = std::clamp(Clean((sv.x * u.x + sv.y * u.y + sv.z * u.z) * scale, 0.f), -limit, limit);    // 音源が聞く人から
    return std::clamp((c + toward) / (c + away), kMinDoppler, kMaxDoppler);
}

Muffle WallMuffle(std::span<const float> rays, float wallVolume) {
    if (rays.empty()) return {};
    float best = 0, sum = 0;
    for (const float r : rays) {
        const float t = std::clamp(Clean(r, 1.f), 0.f, 1.f);
        best = std::max(best, t);
        sum += t;
    }
    const float mean = sum / static_cast<float>(rays.size());
    const float o = 1.f - best;
    const float b = std::max(0.f, (1.f - mean) - o);
    const float wv = std::clamp(Clean(wallVolume, 0.35f), 0.f, 1.f);
    Muffle m;
    m.gain = (1.f - o * (1.f - wv)) * (1.f - 0.2f * b);
    m.cutoffHz = kOpenHz * std::pow(kOccludedHz / kOpenHz, o) * std::pow(kObstructedHz / kOpenHz, b);
    return m;
}

Muffle SmoothMuffle(Muffle from, Muffle to, float dt, float seconds) {
    if (!(dt > 0)) return from;
    if (!(seconds > 0)) return to;
    const float k = 1.f - std::exp(-dt / seconds);
    Muffle m;
    m.gain = from.gain + (to.gain - from.gain) * k;
    const float a = std::max(from.cutoffHz, 1.f), b = std::max(to.cutoffHz, 1.f);
    m.cutoffHz = LogLerp(a, b, k);
    return m;
}

}  // namespace rm::audio
