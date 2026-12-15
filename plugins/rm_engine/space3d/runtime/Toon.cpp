// アニメ塗り (トゥーン): Toon.h を見ること。

#include "rm_engine/space3d/runtime/Toon.h"

#include "rm_engine/space3d/runtime/Mesh.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace rm::space3d {

std::array<std::array<float, 4>, kToonFloat4s> PackToon(const ToonLook& t) {
    const float mode = !t.on ? 0.f : t.autoShade ? 2.f : 1.f;
    const float outline = !t.HasOutline() ? 0.f : t.outline == ToonOutline::Screen ? 1.f : 2.f;
    return {{
        {t.shade.r, t.shade.g, t.shade.b, mode},
        {t.shadeTint.r, t.shadeTint.g, t.shadeTint.b, t.shadeDarkness},
        {t.edge, std::max(t.feather, 0.f), t.capLight ? 1.f : 0.f, t.ao},
        {t.rim.r, t.rim.g, t.rim.b, t.rimPower},
        {t.rimLift, t.rimSoft, t.rimUsual, t.rimBack},
        {t.rimInShadow ? 1.f : 0.f, outline, std::max(t.outlineWidth, 0.f), t.outlineLight},
        {t.outlineColor.r, t.outlineColor.g, t.outlineColor.b, 0.f},
    }};
}

std::vector<Vec3> OutlineNormals(const MeshData& mesh) {
    const size_t n = mesh.vertices.size();
    auto key = [&](uint32_t i) {
        std::array<uint32_t, 3> k;
        std::memcpy(k.data(), &mesh.vertices[i].position, sizeof(k));
        return k;
    };
    std::vector<uint32_t> order(n);
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return key(a) < key(b); });
    std::vector<Vec3> out(n);
    bool split = false;
    for (size_t first = 0; first < n;) {
        size_t end = first + 1;
        while (end < n && key(order[end]) == key(order[first])) ++end;
        Vec3 sum{0, 0, 0};
        const Vec3 one = mesh.vertices[order[first]].normal;
        for (size_t k = first; k < end; ++k) {
            const Vec3 v = mesh.vertices[order[k]].normal;
            sum = {sum.x + v.x, sum.y + v.y, sum.z + v.z};
            if (v.x != one.x || v.y != one.y || v.z != one.z) split = true;
        }
        const float len = std::sqrt(sum.x * sum.x + sum.y * sum.y + sum.z * sum.z);
        for (size_t k = first; k < end; ++k) out[order[k]] = len > 1e-6f ? Vec3{sum.x / len, sum.y / len, sum.z / len} : mesh.vertices[order[k]].normal;
        first = end;
    }
    if (!split) out.clear();
    return out;
}

// (1 つのリテラルは 16 KB まで)
const char kToonHlsl[] = R"(
// アニメ塗りの式 (Toon.h)。純粋な関数だけ。
static const float3 kToonLuma = float3(0.2126, 0.7152, 0.0722);
// 光の当たり h (0..1) を段にする: 境目 edge の前後 feather で 0 から 1 へ (feather 0: くっきり)。
float ToonBand(float h, float edge, float feather) {
    if (feather <= 1e-4) return h >= edge ? 1 : 0;
    return smoothstep(edge - feather, edge + feather, h);
}
// 自動の影の色: 明るい色 lit (線形) を 1. 暗さの分だけ暗く 2. 彩度を少し上げ (暗いと濁って見えるのを防ぐ)
// 3. 色み tint の方へ寄せる (tint を明るさ 1 にして掛ける。灰色の tint: 変わらない)。暗さ 0: lit のまま。
float3 ToonAutoShade(float3 lit, float darkness, float3 tint) {
    const float d = saturate(darkness);
    float3 c = lit * (1 - d);
    const float l = dot(c, kToonLuma);
    c = max(l + (c - l) * (1 + 0.6 * d), 0);
    const float lt = dot(tint, kToonLuma);
    if (lt > 1e-4) c = lerp(c, c * (tint / lt), d);
    return c;
}
// 縁の強さ (0..1): 目に背を向けるほど強い。nv = dot(N, V)。power: 鋭さ、lift: 広さ、soft: ぼかし (1: なめらか、0: くっきり)。
float ToonRim(float nv, float power, float lift, float soft) {
    const float x = pow(saturate(1 - nv + lift), max(power, 1e-3));
    return saturate((x - 0.5) / max(soft, 1e-3) + 0.5);
}
// リムの強さ: 光が物の向こう (逆光) にあるほど back に、目の側から当たるほど usual に。toLight / toEye: 長さ 1。
float ToonBacklight(float3 toLight, float3 toEye, float usual, float back) { return lerp(usual, back, saturate(dot(-toLight, toEye))); }
// 「光で明るくしすぎない」: 光の色 x 強さ e の一番大きい成分を 1 で止める (色の比は保つ)。
float3 ToonLightCap(float3 e, bool cap) {
    const float m = max(max(e.r, e.g), e.b);
    return cap && m > 1 ? e / m : e;
}
// 輪郭線の法線を、休みの姿勢の法線 from から今の法線 to への回転と同じだけ回す (骨・形で動いた頂点: 平均した法線は
// 骨で動かしていないので)。from と to が反対向き: そのまま。
float3 ToonTurnLike(float3 from, float3 to, float3 v) {
    from = normalize(from);
    to = normalize(to);
    const float c = dot(from, to);
    if (c < -0.999) return v;
    const float3 a = cross(from, to);
    return v * c + cross(a, v) + a * (dot(a, v) / (1 + c));
}
)";

}  // namespace rm::space3d
