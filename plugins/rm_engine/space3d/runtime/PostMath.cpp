// 絵の仕上げの純粋な式: PostMath.h を見ること。HLSL の同じもの (PostEffects.cpp の kPostHlsl) と合わせる。

#include "rm_engine/space3d/runtime/PostMath.h"

#include <algorithm>
#include <cmath>

namespace rm::space3d {

namespace {

float Clip01(float v) { return std::clamp(std::isfinite(v) ? v : 0.f, 0.f, 1.f); }

Vec3 Neutral(Vec3 c) {
    const float peak = std::max({c.x, c.y, c.z});
    if (peak < kNeutralStart) return c;
    constexpr float d = 1.f - kNeutralStart;
    const float newPeak = 1.f - d * d / (peak + d - kNeutralStart);
    const float k = newPeak / peak;
    c = {c.x * k, c.y * k, c.z * k};
    // 明るいほど白へ寄せる (飽和した色が平らな塊にならない)。
    const float g = 1.f - 1.f / (0.15f * (peak - newPeak) + 1.f);
    return {c.x + (newPeak - c.x) * g, c.y + (newPeak - c.y) * g, c.z + (newPeak - c.z) * g};
}

}  // namespace

float AcesTone(float v) {
    v = std::max(v, 0.f) * 0.6f;
    return Clip01((v * (2.51f * v + 0.03f)) / (v * (2.43f * v + 0.59f) + 0.14f));
}

Vec3 ToneMap(ToneCurve curve, Vec3 c) {
    auto pos = [](float v) { return std::isfinite(v) ? std::max(v, 0.f) : 0.f; };
    c = {pos(c.x), pos(c.y), pos(c.z)};
    switch (curve) {
        case ToneCurve::Neutral: c = Neutral(c); break;
        case ToneCurve::Aces: c = {AcesTone(c.x), AcesTone(c.y), AcesTone(c.z)}; break;
        case ToneCurve::None: break;
    }
    return {Clip01(c.x), Clip01(c.y), Clip01(c.z)};
}

float Luminance(Vec3 c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }

float TargetEv(float averageLog2, float minEv, float maxEv) {
    if (!std::isfinite(averageLog2)) averageLog2 = std::log2(kMiddleGray);
    const float lo = std::min(minEv, maxEv), hi = std::max(minEv, maxEv);
    return std::clamp(std::log2(kMiddleGray) - averageLog2, lo, hi);
}

float AdaptEv(float current, float target, float dt, float darkSpeed, float brightSpeed) {
    if (!(dt > 0) || !std::isfinite(current)) return target;
    const float speed = std::max(target > current ? darkSpeed : brightSpeed, 0.f);
    return current + (target - current) * (1.f - std::exp(-dt * speed));
}

float SrgbToLinear(float c) {
    if (!std::isfinite(c) || c <= 0) return 0;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

uint32_t BloomSize(uint32_t size, uint32_t level) { return std::max(1u, size >> (level + 1)); }

uint32_t BloomLevels(uint32_t width, uint32_t height) {
    uint32_t n = 0;
    while (n < kBloomLevels && std::min(BloomSize(width, n), BloomSize(height, n)) >= kBloomSmallest) ++n;
    return n;
}

float BloomPart(float brightness, float threshold, float knee) {
    if (!(brightness > 0) || !std::isfinite(brightness)) return 0;
    threshold = std::max(threshold, 0.f);
    const float k = threshold * std::clamp(knee, 0.f, 1.f) + 1e-5f;
    float soft = std::clamp(brightness - threshold + k, 0.f, 2 * k);
    soft = soft * soft / (4 * k);
    return std::clamp(std::max(soft, brightness - threshold) / brightness, 0.f, 1.f);
}

}  // namespace rm::space3d
