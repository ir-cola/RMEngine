// 絵の仕上げの純粋な式: PostMath.h を見ること。HLSL の同じもの (PostEffects.cpp の kPostHlsl) と合わせる。

#include "rm_engine/space3d/runtime/PostMath.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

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

Vec3 WhiteBalance(float temperature, float tint) {
    const float t = std::clamp(std::isfinite(temperature) ? temperature : 0.f, -100.f, 100.f) / 100.f;
    const float g = std::clamp(std::isfinite(tint) ? tint : 0.f, -100.f, 100.f) / 100.f;
    const Vec3 m{1 + 0.3f * t + 0.1f * g, 1 - 0.3f * g, 1 - 0.3f * t + 0.1f * g};
    const float l = Luminance(m);
    return {m.x / l, m.y / l, m.z / l};
}

Vec3 Grade(Vec3 c, const PostSettings& s) {
    auto clean = [](float v) { return std::isfinite(v) ? std::max(v, 0.f) : 0.f; };
    c = {clean(c.x) * clean(s.colorScale.x), clean(c.y) * clean(s.colorScale.y), clean(c.z) * clean(s.colorScale.z)};
    const float contrast = clean(s.contrast);
    auto spread = [&](float v) { return kMiddleGray * std::pow(std::max(v, 1e-10f) / kMiddleGray, contrast); };
    c = {spread(c.x), spread(c.y), spread(c.z)};
    const float l = Luminance(c);
    const float sat = clean(s.saturation);
    return {std::max(l + (c.x - l) * sat, 0.f), std::max(l + (c.y - l) * sat, 0.f), std::max(l + (c.z - l) * sat, 0.f)};
}

float VignettePower(float softness) { return 8.f - 7.f * Clip01(softness); }

float VignetteAmount(float u, float v, float aspect, float intensity, float softness) {
    aspect = std::isfinite(aspect) && aspect > 0 ? aspect : 1.f;
    const float dx = (u - 0.5f) * 2 * aspect, dy = (v - 0.5f) * 2;
    const float r = Clip01(std::sqrt(dx * dx + dy * dy) / std::sqrt(aspect * aspect + 1));
    return Clip01(intensity) * std::pow(r, VignettePower(softness));
}

std::optional<CubeLut> ParseCube(std::string_view text, std::string* error) {
    auto fail = [&](std::string why) -> std::optional<CubeLut> {
        if (error) *error = std::move(why);
        return std::nullopt;
    };
    CubeLut lut;
    size_t lineNo = 0;
    size_t at = 0;
    if (text.starts_with("\xEF\xBB\xBF")) at = 3;
    // 空白で区切った数を読む。
    auto numbers = [](std::string_view s, float* out, int want) {
        int n = 0;
        size_t i = 0;
        while (i < s.size()) {
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
            if (i >= s.size()) break;
            if (n == want) return -1;
            size_t j = i;
            while (j < s.size() && s[j] != ' ' && s[j] != '\t') ++j;
            float v = 0;
            const auto r = std::from_chars(s.data() + i, s.data() + j, v);
            if (r.ec != std::errc() || r.ptr != s.data() + j || !std::isfinite(v)) return -1;
            out[n++] = v;
            i = j;
        }
        return n;
    };
    while (at <= text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(at, end - at);
        at = end + 1;
        ++lineNo;
        if (const size_t hash = line.find('#'); hash != std::string_view::npos) line = line.substr(0, hash);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
        if (line.empty()) continue;
        const size_t space = line.find_first_of(" \t");
        const std::string_view key = line.substr(0, space);
        const std::string_view rest = space == std::string_view::npos ? std::string_view{} : line.substr(space + 1);
        if (key == "TITLE") continue;
        if (key == "LUT_1D_SIZE") return fail("1D の色の表 (LUT_1D_SIZE) は読めません。3D の表 (LUT_3D_SIZE) にしてください");
        if (key == "LUT_3D_SIZE") {
            float n = 0;
            if (!lut.data.empty() || lut.size != 0 || numbers(rest, &n, 1) != 1 || n != std::floor(n) || n < 2 || n > static_cast<float>(kLutLargest)) {
                return fail(std::format("{} 行目: LUT_3D_SIZE は 2 から {} の整数で、色の前に 1 度だけ書きます", lineNo, kLutLargest));
            }
            lut.size = static_cast<uint32_t>(n);
            lut.data.reserve(static_cast<size_t>(lut.size) * lut.size * lut.size);
            continue;
        }
        if (key == "DOMAIN_MIN" || key == "DOMAIN_MAX") {
            float v[3];
            if (numbers(rest, v, 3) != 3) return fail(std::format("{} 行目: {} には 3 つの数が要ります", lineNo, key));
            (key == "DOMAIN_MIN" ? lut.domainMin : lut.domainMax) = {v[0], v[1], v[2]};
            continue;
        }
        if (key == "LUT_3D_INPUT_RANGE") {
            float v[2];
            if (numbers(rest, v, 2) != 2) return fail(std::format("{} 行目: LUT_3D_INPUT_RANGE には 2 つの数が要ります", lineNo));
            lut.domainMin = {v[0], v[0], v[0]};
            lut.domainMax = {v[1], v[1], v[1]};
            continue;
        }
        float v[3];
        if (numbers(line, v, 3) != 3) {
            if ((key[0] >= 'A' && key[0] <= 'Z') && lut.data.empty()) continue;  // (知らない見出し: 飛ばす)
            return fail(std::format("{} 行目: 色の行は 3 つの数です", lineNo));
        }
        if (lut.size == 0) return fail(std::format("{} 行目: 色の前に LUT_3D_SIZE が要ります", lineNo));
        if (lut.data.size() >= static_cast<size_t>(lut.size) * lut.size * lut.size) return fail(std::format("{} 行目: 色が多すぎます", lineNo));
        lut.data.push_back({v[0], v[1], v[2]});
    }
    if (lut.size == 0) return fail("LUT_3D_SIZE がありません (.cube の 3D の色の表ではありません)");
    const size_t want = static_cast<size_t>(lut.size) * lut.size * lut.size;
    if (lut.data.size() != want) return fail(std::format("色の数が {} 個です ({} x {} x {} = {} 個のはず)", lut.data.size(), lut.size, lut.size, lut.size, want));
    for (int k = 0; k < 3; ++k) {
        const float lo = k == 0 ? lut.domainMin.x : k == 1 ? lut.domainMin.y : lut.domainMin.z;
        const float hi = k == 0 ? lut.domainMax.x : k == 1 ? lut.domainMax.y : lut.domainMax.z;
        if (!(hi > lo)) return fail("DOMAIN_MAX は DOMAIN_MIN より大きくしてください");
    }
    return lut;
}

float DofAmount(float distance, float focus, float range, bool near) {
    if (!std::isfinite(distance)) return 1;
    focus = std::isfinite(focus) ? std::max(focus, 0.f) : 0.f;
    const float half = (std::isfinite(range) ? std::max(range, 0.f) : 0.f) * 0.5f;
    const float farEdge = focus + half, nearEdge = std::max(focus - half, 0.f);
    if (distance > farEdge) return Clip01((distance - farEdge) / std::max(focus, 0.01f));
    if (near && distance < nearEdge) return Clip01((nearEdge - distance) / std::max(nearEdge, 0.01f));
    return 0;
}

float DofRadius(uint32_t height, float strength) {
    const float h = static_cast<float>(height);
    return std::min(0.01f * h * (std::isfinite(strength) ? std::max(strength, 0.f) : 1.f), 0.06f * h);
}

bool WantsVelocity(const PostSettings* s) { return s && (s->taa || s->motionBlur || s->showVelocity); }

float MotionScale(float strength, float dt) {
    if (!(dt > 0) || !std::isfinite(dt) || !std::isfinite(strength) || strength <= 0) return 0;
    return std::min(strength * (1.f / 60.f) / std::max(dt, 1e-3f), 8.f);
}

float MotionLimit(uint32_t height, float percent) {
    const float p = std::isfinite(percent) ? std::clamp(percent, 0.f, 25.f) : 4.f;
    return static_cast<float>(height) * p / 100.f;
}

uint32_t AoSize(uint32_t size) { return std::max(1u, (size + 1) / 2); }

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

float BloomMix(float scatter) {
    const float s = std::isfinite(scatter) ? std::clamp(scatter, 0.f, 1.f) : 0.7f;
    return kBloomMixMin + (kBloomMixMax - kBloomMixMin) * s;
}

}  // namespace rm::space3d
