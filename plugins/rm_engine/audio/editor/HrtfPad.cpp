#include "rm_engine/audio/editor/HrtfPad.h"

#include <algorithm>
#include <cmath>

namespace rm::audio {

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kDeg = 180.f / kPi;

float Finite(float v, float fallback = 0.f) { return std::isfinite(v) ? v : fallback; }

// -180..180 に。
float WrapAzimuth(float a) {
    a = std::fmod(Finite(a), 360.f);
    if (a > 180.f) a -= 360.f;
    if (a <= -180.f) a += 360.f;
    return a;
}

}  // namespace

PadDirection PadToDirection(Vec2 point) {
    const float x = Finite(point.x), y = Finite(point.y);
    const float len = std::sqrt(x * x + y * y);
    PadDirection d;
    d.azimuth = len > 1e-5f ? WrapAzimuth(std::atan2(x, y) * kDeg) : 0.f;
    d.distance = std::clamp(std::min(len, 1.f) * kPadMaxDistance, kPadMinDistance, kPadMaxDistance);
    return d;
}

Vec2 DirectionToPad(float azimuth, float distance) {
    const float a = WrapAzimuth(azimuth) / kDeg;
    const float r = std::clamp(Finite(distance, kPadStartDistance), kPadMinDistance, kPadMaxDistance) / kPadMaxDistance;
    return {std::sin(a) * r, std::cos(a) * r};
}

float ElevationToPosition(float elevation) {
    const float e = std::clamp(Finite(elevation), kElevationMin, kElevationMax);
    return (e - kElevationMin) / (kElevationMax - kElevationMin);
}

float PositionToElevation(float position) {
    const float t = std::clamp(Finite(position, 0.5f), 0.f, 1.f);
    return std::clamp(std::round(kElevationMin + t * (kElevationMax - kElevationMin)), kElevationMin, kElevationMax);
}

Vec3 PreviewSourcePosition(float azimuth, float elevation, float distance) {
    const float a = WrapAzimuth(azimuth) / kDeg;
    const float e = std::clamp(Finite(elevation), kElevationMin, kElevationMax) / kDeg;
    const float d = std::max(0.f, Finite(distance));
    return {d * std::sin(a) * std::cos(e), d * std::sin(e), d * std::cos(a) * std::cos(e)};
}

int AzimuthOctant(float azimuth) {
    const float a = WrapAzimuth(azimuth);
    const float from = a < 0 ? a + 360.f : a;  // 0..360 (右回り)
    const int o = static_cast<int>(std::floor((from + 22.5f) / 45.f)) % 8;
    // 0 前、1 右前、2 右、3 右後ろ、4 後ろ、5 左後ろ、6 左、7 左前 (右回りの順そのまま)
    return o;
}

}  // namespace rm::audio
