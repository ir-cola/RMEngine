#include "rm_engine/weather/runtime/RainShafts.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace rm::weather {

const char kRainShaftHlsl[] = R"(
cbuffer Shafts : register(b4) {
    float4x4 shaftViewProj;
    float4 shaftLight;  // rgb: 雨雲の下の光
    float4 shaftLook;   // x: 秒、y: 消えきる近さ、z: 見え始める距離、w: 薄れきる遠さ
};
struct ShaftIn {
    float3 pos : POSITION;
    float2 uv : TEXCOORD0;    // u: 横 (-1 .. 1)、v: 0 下 .. 1 上
    float4 look : TEXCOORD1;  // x: 板 1 枚のアルファ、y: 模様の種、z: カメラからの距離 (m)、w: 雪の割合
    float tone : TEXCOORD2;   // 光に掛ける明るさ
};
struct ShaftOut {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
    float4 look : TEXCOORD1;
    float2 more : TEXCOORD2;  // x: 明るさ、y: 高さ (m)
};
ShaftOut ShaftVS(ShaftIn i) {
    ShaftOut o;
    o.pos = mul(shaftViewProj, float4(i.pos, 1));
    o.uv = i.uv;
    o.look = i.look;
    o.more = float2(i.tone, i.pos.y);
    return o;
}
// sin を使わないハッシュ (大きな数でも崩れない)。
float ShaftHash(float2 p) {
    float3 q = frac(p.xyx * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return frac((q.x + q.y) * q.z);
}
// なめらかな値のノイズ: 格子の点の値の間をなめらかにつなぐ (列の境目に段が出ない)。0 .. 1。
float ShaftNoise(float2 p) {
    float2 c = floor(p), f = frac(p);
    f = f * f * (3 - 2 * f);
    float a = ShaftHash(c), b = ShaftHash(c + float2(1, 0)), d = ShaftHash(c + float2(0, 1)), e = ShaftHash(c + float2(1, 1));
    return lerp(lerp(a, b, f.x), lerp(d, e, f.x), f.y);
}
float4 ShaftPS(ShaftOut i) : SV_Target {
    float snow = saturate(i.look.w);
    // 模様: 雨は細く (板の幅に 16 列) 縦に長い (30 m) 筋が速く (8 m/s) 落ちる。雪は大きく (5 列・12 m) ぼんやりした
    // 塊がゆっくり (1 m/s)。みぞれは間。
    float columns = lerp(16.0, 5.0, snow);
    float rows = lerp(30.0, 12.0, snow);
    float fall = lerp(8.0, 1.0, snow);
    float2 p = float2((i.uv.x * 0.5 + 0.5) * columns + i.look.y * 0.37, (i.more.y + shaftLook.x * fall) / rows);
    float n = ShaftNoise(p) * 0.65 + ShaftNoise(p * float2(2.03, 1.97) + 17.0) * 0.35;
    // 濃淡: 雪は弱い。遠いほど弱く (細かい模様が遠くでちらつかない)。平均が 1 になるようにそろえる。
    float contrast = lerp(0.5, 0.25, snow) * (1 - 0.7 * smoothstep(250.0, 1000.0, i.look.z));
    float streak = (1 - contrast * (1 - n)) / (1 - contrast * 0.5);
    float a = i.look.x * streak * (1 - smoothstep(0.0, 1.0, abs(i.uv.x)));    // 横 (隣の板と足して同じ濃さ: kShaftWidthCells)
    a *= smoothstep(0.0, 0.06, i.uv.y) * (1 - smoothstep(0.7, 1.0, i.uv.y));  // 下と上 (雲の中) の端
    a *= smoothstep(shaftLook.y, shaftLook.z, i.look.z) * (1 - smoothstep(shaftLook.w * 0.8, shaftLook.w, i.look.z));  // 近く (粒) と遠く
    if (a <= 0.0002) discard;
    // 色: 雨雲の下の光 x 明るさ (雨は灰色、雪は白: 色みを抜く)。模様でほんの少し明暗。
    float grey = dot(shaftLight.rgb, float3(0.3, 0.59, 0.11));
    float3 c = lerp(shaftLight.rgb, grey.xxx, 0.5 * snow) * i.more.x * lerp(0.94, 1.04, n);
    return float4(c, a);
}
)";

ShaftLook ShaftLookOf(float rain, float snow) {
    const float r = std::isfinite(rain) ? std::clamp(rain, 0.f, 1.f) : 0.f;
    const float s = std::isfinite(snow) ? std::clamp(snow, 0.f, 1.f) : 0.f;
    ShaftLook look;
    look.alpha = r * r * (kRainShaftAlpha + (kSnowShaftAlpha - kRainShaftAlpha) * s);
    const float rainTone = 0.9f - 0.35f * r;  // (強い雨ほど暗い灰色)
    const float snowTone = 1.4f - 0.2f * r;   // (雪は白く明るい)
    look.tone = rainTone + (snowTone - rainTone) * s;
    return look;
}

void RainShaftsOf(const PlaceClouds& map, int cells, float cell, Vec3 eye, std::vector<RainShaft>& out) {
    out.clear();
    if (cells <= 0 || !(cell > 0) || !std::isfinite(cell) || !std::isfinite(map.firstX) || !std::isfinite(map.firstZ) || !std::isfinite(eye.x) ||
        !std::isfinite(eye.z))
        return;
    const size_t count = static_cast<size_t>(cells) * static_cast<size_t>(cells);
    if (map.rains.size() != count) return;
    const bool snows = map.snows.size() == count;
    struct Spot {
        float d2;
        RainShaft shaft;
    };
    std::vector<Spot> spots;
    const float reach2 = kShaftReach * kShaftReach, near2 = kShaftNear * kShaftNear;
    for (int j = 0; j < cells; ++j) {
        for (int i = 0; i < cells; ++i) {
            const size_t k = static_cast<size_t>(j) * static_cast<size_t>(cells) + static_cast<size_t>(i);
            const float r = PlaceFallsAt(map, k);  // (描いた雨雲と、土地の天気の雨)
            if (!std::isfinite(r) || r < kLeastRainForShaft) continue;
            RainShaft s;
            s.x = map.firstX + static_cast<float>(i) * cell;
            s.z = map.firstZ + static_cast<float>(j) * cell;
            const float dx = s.x - eye.x, dz = s.z - eye.z;
            const float d2 = dx * dx + dz * dz;
            if (d2 > reach2 || d2 < near2) continue;
            s.width = cell * kShaftWidthCells;
            s.rain = std::min(r, 1.f);
            // 手前 (カメラの方) の降るマス: 1 マスずつ kShaftFrontSteps マスまで (粒の見える近くは数えない)。
            const float d = std::sqrt(d2);
            float front = 0;
            for (int step = 1; step <= kShaftFrontSteps && front < kShaftFrontTo; ++step) {
                const float t = static_cast<float>(step) * cell;
                if (!(t < d - kShaftNear)) break;
                const int fi = static_cast<int>(std::lround(static_cast<float>(i) - dx / d * static_cast<float>(step)));
                const int fj = static_cast<int>(std::lround(static_cast<float>(j) - dz / d * static_cast<float>(step)));
                if (fi < 0 || fj < 0 || fi >= cells || fj >= cells) break;
                const float there = PlaceFallsAt(map, static_cast<size_t>(fj) * static_cast<size_t>(cells) + static_cast<size_t>(fi));
                if (std::isfinite(there) && there >= kLeastRainForShaft) front += std::clamp(there / s.rain, 0.f, 1.f) * std::clamp(there / kShaftFrontRain, 0.f, 1.f);
            }
            if (front >= kShaftFrontTo) continue;
            if (front > kShaftFrontFrom) {
                const float u = (front - kShaftFrontFrom) / (kShaftFrontTo - kShaftFrontFrom);
                s.fade = 1.f - u * u * (3.f - 2.f * u);
            }
            s.snow = snows && std::isfinite(map.snows[k]) ? std::clamp(map.snows[k], 0.f, 1.f) : 0.f;
            // マスの真ん中は、答える者によって番号ちょうどか番号 + 0.5 (CloudMapFor): どちらでもそのマスの番号に。
            const auto index = [cell](float at, float drift) {
                const double i = std::floor((static_cast<double>(at) - (std::isfinite(drift) ? drift : 0.f)) / cell + 0.25);
                return static_cast<uint32_t>(static_cast<uint64_t>(static_cast<int64_t>(std::clamp(i, -1e9, 1e9))));
            };
            const uint32_t wi = index(s.x, map.driftX), wj = index(s.z, map.driftZ);
            s.seed = (wi * 73856093u) ^ (wj * 19349663u);
            spots.push_back({d2, s});
        }
    }
    std::sort(spots.begin(), spots.end(), [](const Spot& a, const Spot& b) { return a.d2 < b.d2; });
    if (spots.size() > kMostShafts) {
        spots.resize(kMostShafts);
        // 上限で切った: 切った遠さの 7 割から先を薄れさせる (幕が輪の形でぷつりと切れない)。
        const float last = std::sqrt(spots.back().d2), from = last * 0.7f;
        for (Spot& s : spots) {
            const float d = std::sqrt(s.d2);
            if (d <= from || !(last > from)) continue;
            const float t = std::clamp((d - from) / (last - from), 0.f, 1.f);
            s.shaft.fade *= 1.f - t * t * (3.f - 2.f * t);
        }
    }
    // 遠い順 (後ろから描く)。
    for (auto it = spots.rbegin(); it != spots.rend(); ++it) out.push_back(it->shaft);
}

void ShaftQuads(std::span<const RainShaft> shafts, Vec3 eye, float bottom, float top, Vec2 wind, std::vector<ShaftVertex>& out) {
    out.clear();
    out.reserve(shafts.size() * 6);
    const float height = top - bottom;
    const Vec2 push{std::isfinite(wind.x) ? -wind.x * height : 0.f, std::isfinite(wind.y) ? -wind.y * height : 0.f};
    for (const RainShaft& s : shafts) {
        // カメラの方へ縦の軸で回す: 横の向き = (カメラへの向き) を 90 度回したもの。
        float dx = eye.x - s.x, dz = eye.z - s.z;
        const float d = std::sqrt(dx * dx + dz * dz);
        if (d > 1e-4f) dx /= d, dz /= d;
        else dx = 0, dz = 1;
        const float rx = -dz * s.width * 0.5f, rz = dx * s.width * 0.5f;
        // 傾き: 風 / 落ちる速さ (雪はゆっくり落ちるので大きく流れる。みぞれは間)。
        const float snow = std::isfinite(s.snow) ? std::clamp(s.snow, 0.f, 1.f) : 0.f;
        const float fall = kShaftFall + (kSnowShaftFall - kShaftFall) * snow;
        const Vec2 lean{push.x / fall, push.y / fall};
        const ShaftLook look = ShaftLookOf(s.rain, snow);
        const float fade = std::isfinite(s.fade) ? std::clamp(s.fade, 0.f, 1.f) : 1.f;
        const auto corner = [&](float u, float v) {
            ShaftVertex vtx;
            vtx.position = {s.x + rx * u + lean.x * v, bottom + height * v, s.z + rz * u + lean.y * v};
            vtx.u = u, vtx.v = v;
            vtx.alpha = look.alpha * fade;
            vtx.seed = static_cast<float>(s.seed % 997u);
            vtx.away = d;
            vtx.snow = snow;
            vtx.tone = look.tone;
            return vtx;
        };
        const ShaftVertex a = corner(-1, 0), b = corner(1, 0), c = corner(1, 1), e = corner(-1, 1);
        for (const ShaftVertex& v : {a, b, c, a, c, e}) out.push_back(v);
    }
}

}  // namespace rm::weather
