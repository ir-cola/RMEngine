#include "rm_engine/theme_explore/editor/Scenes.h"

#include "rm_engine/theme_explore/editor/Motion.h"

#include <algorithm>
#include <cmath>

namespace rm::theme_explore::scenes {

namespace {

using editor::w::BackdropScene;
using editor::w::BackdropSprite;
using editor::w::SpriteShape;

// 面積に比べた数 (少なくとも `least`、多くても `most`)。
uint32_t CountFor(const ui::Rect& w, float perArea, uint32_t least, uint32_t most) {
    return std::clamp(static_cast<uint32_t>(w.w * w.h / perArea), least, most);
}

// ================================================================================================
// 宇宙: 歪めたノイズの星雲 (ガスのもやと暗い塵の筋)、淡い天の川の帯、光と影と大気のある惑星。
// 粒 = 3 つの深さの星 (流れる速さが違う・またたく・明るい星は光の筋)、ときどき流れ星。
// look[0] = 惑星 (x, y, 半径, 出すなら 1)。
// ================================================================================================
constexpr char kSpaceHlsl[] = R"(
// 筋の立つノイズ (山の稜線のように細い明るい筋: 星雲のフィラメント)。だいたい 0 .. 1。
float Ridged(float2 p, int octaves) {
    float sum = 0.0, amp = 0.5, norm = 0.0;
    const float2x2 turn = float2x2(0.80, 0.60, -0.60, 0.80);
    for (int i = 0; i < octaves; ++i) {
        float r = 1.0 - abs(Noise(p) * 2.0 - 1.0);
        sum += amp * r * r;
        norm += amp;
        p = mul(turn, p) * 2.07 + 31.7;
        amp *= 0.5;
    }
    return sum / norm;
}
// 星雲と、星の光の霧 (粗い場)。
float3 Field(float2 p) {
    float s = min(size.x, size.y);
    float2 q = p / s;
    float t = time;
    float3 col = float3(0, 0, 0);
    // 星雲のある所: 左上から右下へゆるく曲がる大きな雲の帯 (残りは暗い星空)。
    float2 c = q - float2(0.40, 0.48) * size / s;
    float bend = c.y - 0.28 * c.x - 0.30 * c.x * c.x;
    float region = exp(-bend * bend * 5.0) * smoothstep(1.30, 0.05, length(c * float2(0.55, 1.0)));
    // 少しだけ歪めたノイズ (歪めすぎると大理石の模様になる)。ゆっくり流れ、形を変える。
    float2 n = q * 1.5 + float2(t * 0.0016, -t * 0.0006);
    float2 w1 = float2(Fbm(n * 0.8 + float2(1.7, 9.2) + t * 0.0025, 4), Fbm(n * 0.8 + float2(8.3, 2.8) - t * 0.0020, 4)) - 0.5;
    float2 m = n + 0.9 * w1;
    float big = Fbm(m * 0.9, 5);
    float fine = Fbm(m * 3.1 + 7.0, 6);
    float fil = Ridged(m * 2.2 + 3.0, 5);
    float body = region * smoothstep(0.32, 0.74, big);
    float density = body * (0.25 + 1.9 * fine * fine);
    float strands = body * smoothstep(0.55, 0.95, fil);
    float dust = smoothstep(0.52, 0.70, Fbm(m * 2.0 + 21.0 + 0.6 * w1, 6)) * smoothstep(0.2, 0.55, big);
    // 色: 水素の赤紫、酸素の青緑、反射の青
    float3 hydrogen = float3(0.70, 0.13, 0.42);
    float3 oxygen = float3(0.07, 0.42, 0.55);
    float3 reflectBlue = float3(0.15, 0.22, 0.70);
    float mixA = smoothstep(0.38, 0.66, Fbm(m * 0.6 + 40.0, 3));
    float mixB = smoothstep(0.52, 0.78, Fbm(m * 1.2 + 55.0, 3));
    float3 tint = lerp(lerp(reflectBlue, hydrogen, mixA), oxygen, mixB * 0.65);
    col += tint * density * 0.58;
    col += lerp(tint, float3(1.0, 0.80, 0.85), 0.45) * strands * 0.34;
    col += float3(1.0, 0.85, 0.82) * pow(saturate(density * 1.25), 5.0) * 0.20;  // 明るい芯
    col *= 1.0 - 0.70 * dust;
    // 全体に、ごく淡い光の霧 (遠い星の集まり)
    col += float3(0.018, 0.020, 0.042) * smoothstep(0.3, 0.8, Fbm(q * 2.5 + 11.0, 4)) * (0.4 + region);
    return col;
}
// 惑星の輪の濃さ (rr = 輪の面の上の、球の半径を 1 とした距離。e = ぼかす幅)。すき間のある数本の帯。
float Ring(float rr, float e) {
    float a = smoothstep(1.38 - e, 1.42 + e, rr) * smoothstep(2.25 + e, 2.18 - e, rr);
    a *= 0.50 + 0.50 * Noise(float2(rr * 26.0, 0.5));
    a *= 1.0 - 0.85 * smoothstep(0.035 + e, 0.0, abs(rr - 1.86));  // すき間
    return a;
}
// 惑星 (look[0] = x, y, 半径, 出すなら 1): 光と影と大気、傾いた輪 (球の影が輪に、輪の影が球に落ちる)。
float3 Sharp(float2 p, float3 col) {
    if (look[0].w < 0.5) return col;
    float R = look[0].z;
    float2 d = (p - look[0].xy) / R;
    if (abs(d.x) > 2.6 || abs(d.y) > 2.0) return col;
    float t = time;
    float r2 = dot(d, d), r = sqrt(r2);
    float e = 0.7 / (pixelScale * R);  // 1 ピクセルの幅 (半径を 1 として)
    float cover = 1.0 - smoothstep(1.0 - e, 1.0 + e, r);
    float3 L = normalize(float3(-0.80, -0.38, 0.46));
    // 輪の面: 画面の上で傾け (ca, sa)、奥へ寝かせた円盤。見える形はひしゃげた楕円 (縦が flat 倍)。
    // 回した座標で、点 (x, y) の奥行き z = y / flat * lean。y > 0 (下) が手前。
    const float ca = cos(-0.33), sa = sin(-0.33), flat = 0.26, lean = sqrt(1.0 - flat * flat);
    float2 u = float2(ca * d.x - sa * d.y, sa * d.x + ca * d.y);
    float3 Lr = float3(ca * L.x - sa * L.y, sa * L.x + ca * L.y, L.z);
    float rr = length(float2(u.x, u.y / flat));
    float ringA = Ring(rr, e / flat) * 0.80;
    float3 ringCol = float3(0.60, 0.53, 0.44) * (0.65 + 0.35 * Noise(float2(rr * 9.0, 3.3)));
    // 球の影が輪に落ちる: 輪の点から光の方へ進むと球に当たるか。
    float3 P = float3(u, u.y / flat * lean);
    float b = dot(P, Lr), disc = b * b - (dot(P, P) - 1.0);
    float shade = b < 0.0 ? smoothstep(-0.02, 0.05, disc) : 0.0;
    ringCol *= 1.0 - 0.92 * shade;
    bool front = u.y > 0.0;
    if (!front) col = lerp(col, ringCol, ringA);
    // 球: 帯のあるガスの星 (輪と同じ傾きの軸のまわりに、ゆっくり回る)
    float3 sn = float3(d, sqrt(saturate(1.0 - r2)));
    float lighting = dot(sn, L);
    float day = smoothstep(-0.12, 0.55, lighting);
    float lat = sn.y * ca + sn.x * sa;
    float lon = atan2(sn.x * ca - sn.y * sa, sn.z);
    float turb = Fbm(float2(lon * 2.2 + t * 0.012, lat * 6.0), 5);
    float bands = 0.5 + 0.5 * sin(lat * 19.0 + 2.2 * turb + 1.1 * sin(lat * 6.0));
    float fineBands = 0.5 + 0.5 * sin(lat * 55.0 + 3.0 * turb);
    float3 surf = lerp(float3(0.66, 0.52, 0.39), float3(0.86, 0.78, 0.65), bands * 0.8 + fineBands * 0.2);
    surf = lerp(surf, float3(0.56, 0.38, 0.28), smoothstep(0.58, 0.85, Fbm(float2(lon * 3.0 + t * 0.016, lat * 12.0), 5)) * 0.35);
    float limb = pow(saturate(sn.z), 0.50);
    // 輪の影が球に落ちる: 球の点から光の方へ進み、輪の面に当たった所の輪の濃さ。
    float3 S = float3(ca * sn.x - sa * sn.y, sa * sn.x + ca * sn.y, sn.z);
    float3 Nr = float3(0.0, lean / flat, -1.0);
    float k = -dot(Nr, S) / dot(Nr, Lr);
    float3 H = S + k * Lr;
    float ringShadow = k > 0.0 ? Ring(length(float2(H.x, H.y / flat)), 0.03) : 0.0;
    float3 planet = surf * day * limb * 0.58 * (1.0 - 0.70 * ringShadow);
    float rim = pow(1.0 - saturate(sn.z), 3.0) * saturate(lighting + 0.25);
    planet += float3(0.30, 0.48, 0.90) * rim * 0.20;
    col = col * (1.0 - cover) + planet * cover;
    if (front) col = lerp(col, ringCol, ringA);
    // 大気のにじみ (光の側)
    float outside = max(r - 1.0, 0.0);
    float facing = saturate(dot(normalize(d + 1e-4), normalize(L.xy)) * 0.8 + 0.25);
    col += float3(0.22, 0.40, 0.95) * exp(-outside * 20.0) * (1.0 - cover) * facing * 0.18;
    return col;
}
)";

void SpaceFill(BackdropScene& scene, const ui::Rect& w, double t, bool floating) {
    const float m = std::min(w.w, w.h);
    const float radius = std::clamp(m * 0.085f, 34.f, 105.f);
    const Vec2 planet{w.x + w.w - std::max(w.w * 0.16f, 2.6f * radius), w.y + std::max(w.h * 0.25f, 1.9f * radius)};
    const bool showPlanet = !floating && w.w > 5.f * radius && w.h > 4.f * radius;
    scene.look[0] = planet.x, scene.look[1] = planet.y, scene.look[2] = radius, scene.look[3] = showPlanet ? 1.f : 0.f;

    const uint32_t stars = CountFor(w, floating ? 1100.f : 650.f, 80, 4000);
    scene.sprites.reserve(stars + 1);
    for (uint32_t i = 0; i < stars; ++i) {
        const motion::Star s = motion::StarAt(w, i, t, 0x5A01u);
        if (showPlanet) {  // 惑星の後ろの星は見えない
            const float dx = s.at.x - planet.x, dy = s.at.y - planet.y;
            if (dx * dx + dy * dy < radius * radius * 1.02f) continue;
        }
        BackdropSprite b;
        b.at = s.at;
        b.radius = s.radius;
        b.color = motion::StarColor(s.temperature).Alpha(s.brightness * (s.layer == 0 ? 0.85f : 1.f));
        b.shape = SpriteShape::Star;
        b.spikes = s.layer == 2 && s.brightness > 0.7f ? (s.brightness - 0.7f) * 2.5f : 0.f;
        scene.sprites.push_back(b);
    }
    if (const motion::Meteor me = motion::MeteorAt(w, t, 0x5A02u); me.visible && !floating) {
        BackdropSprite b;
        b.at = me.head;
        b.tail = me.tail;
        b.radius = 1.1f;
        b.color = Color{0.85f, 0.92f, 1.f, me.brightness};
        b.shape = SpriteShape::Streak;
        scene.sprites.push_back(b);
    }
}

// ================================================================================================
// 深海: 上から届く光が深さで消えていく水、ゆらめく光の筋 (god rays)、水面近くのコースティクス (光の網)、
// 漂うにごり、海の底の岩のかげ。粒 = マリンスノー、海の底から上る泡、ゆっくり明滅する生き物の光。
// look[0] = (光の元の x, 海の底を出すなら 1, 0, 0)。
// ================================================================================================
constexpr char kDeepSeaHlsl[] = R"(
// 水面を通った光の網 (よく知られた、波の式を重ねる作り方)。
float Caustic(float2 uv, float t) {
    float2 p = uv * 6.28318 - 250.0;
    float2 i = p;
    float c = 1.0;
    const float inten = 0.005;
    [unroll] for (int n = 0; n < 4; ++n) {
        float tt = t * (1.0 - 3.5 / float(n + 1));
        i = p + float2(cos(tt - i.x) + sin(tt + i.y), sin(tt - i.y) + cos(tt + i.x));
        c += 1.0 / length(float2(p.x / (sin(i.x + tt) / inten), p.y / (cos(i.y + tt) / inten)));
    }
    c /= 4.0;
    c = 1.17 - pow(c, 1.4);
    return pow(abs(c), 8.0);
}
// 水・光の筋・光の網・にごり (粗い場)。
float3 Field(float2 p) {
    float t = time;
    float y = p.y / size.y;
    float2 q = p / size.y;
    // 水: 上ほど明るい青緑、深いほど暗い青、底はほとんど黒。
    float3 col = float3(0.010, 0.135, 0.165) * exp(-y * 2.9) + float3(0.000, 0.020, 0.045) * exp(-y * 0.9);
    // 水面の明るさ (上の端。光の元の上ほど明るく、波でゆらめく)
    float sx = (p.x - look[0].x) / size.y;
    float surface = exp(-y * 14.0) * (0.55 + 0.45 * Noise(float2(q.x * 6.0 + t * 0.15, t * 0.25))) * exp(-sx * sx * 1.2);
    col += float3(0.10, 0.32, 0.34) * surface;
    // 光の筋: ウィンドウの上の外にある光の元から、少し広がって差しこむ。
    float2 src = float2(look[0].x, -size.y * 0.75);
    float2 d = p - src;
    float ang = atan2(d.x, d.y);
    float shafts = 0.62 * Noise(float2(ang * 15.0, t * 0.10)) + 0.38 * Noise(float2(ang * 41.0 + 3.1, t * 0.19));
    shafts = smoothstep(0.42, 0.92, shafts);
    float shimmer = 0.70 + 0.30 * Noise(float2(ang * 90.0, t * 0.8 - y * 2.0));
    float fade = exp(-y * 2.2) * (0.35 + 0.65 * smoothstep(-0.2, 0.25, y));
    col += float3(0.20, 0.48, 0.50) * shafts * shimmer * fade * 0.40;
    // 水面の近くの光の網
    float cs = Caustic(q * 1.3 + float2(t * 0.006, 0.0), t * 0.30);
    col += float3(0.22, 0.50, 0.50) * cs * exp(-y * 6.5) * 0.22 * (0.5 + 0.5 * shafts);
    // 漂うにごり (大きなもや)
    float haze = Fbm(q * 2.2 + float2(t * 0.010, -t * 0.003), 5);
    col *= 0.70 + 0.55 * haze;
    return col;
}
// 海藻 1 本のかげの濃さ: 根もと x0、高さ h (DIP)、太さ wd、揺れの位相 ph。葉が左右に交互に付く。
float Kelp(float2 p, float x0, float h, float wd, float ph) {
    float up = (size.y - p.y) / h;  // 根もと 0 .. 先 1
    if (up < 0.0 || up > 1.0) return 0.0;
    float sway = (sin(time * 0.50 + ph + up * 2.0) * 0.6 + sin(time * 0.29 + ph * 1.7 + up * 3.3) * 0.4) * 0.10 * h * up * up;
    float cx = x0 + sway + 0.03 * h * sin(up * 4.0 + ph);
    float dx = p.x - cx;
    float leaf = pow(abs(sin(up * 16.0 + ph)), 3.0);  // 葉: 茎から左右に交互に出る
    float side = sin(up * 16.0 + ph) > 0.0 ? 1.0 : -1.0;
    float stem = lerp(wd * 0.35, wd * 0.12, up);
    float blade = wd * leaf * (1.0 - up * 0.6) * (dx * side > 0.0 ? 1.0 : 0.25);
    float wdt = stem + blade;
    float aa = 0.8 / pixelScale;
    return (1.0 - smoothstep(wdt - aa, wdt + aa, abs(dx))) * smoothstep(1.0, 0.92, up);
}
// 海の底の岩 (遠い列と近い列) と、揺れる海藻のかげ (画面の細かさ)。look[0].y = 出すなら 1。
float3 Sharp(float2 p, float3 col) {
    if (look[0].y < 0.5) return col;
    float y = p.y / size.y;
    if (y < 0.45) return col;
    float x = p.x / size.y;
    float aa = 0.8 / (pixelScale * size.y);
    // 遠い岩 (にごりで薄い)
    float far = 1.0 - (0.10 + 0.42 * saturate(Fbm(float2(x * 1.1 + 5.0, 1.7), 4) - 0.38));
    float farRock = smoothstep(far - aa, far + aa, y);
    // 近い岩
    float ground = 1.0 - (0.035 + 0.30 * saturate(Fbm(float2(x * 1.9, 3.7), 4) - 0.40) + 0.025 * Fbm(float2(x * 9.0, 1.3), 3));
    float rock = smoothstep(ground - aa, ground + aa, y);
    float lip = exp(-max(y - ground, 0.0) * 160.0) * rock;  // 岩の上の縁は、上からの光でかすかに明るい
    float shadow = farRock * 0.45;
    // 海藻: 遠い群れ (薄い) と近い群れ (濃い)
    float farKelp = 0.0, nearKelp = 0.0;
    [unroll] for (int k = 0; k < 6; ++k) {
        float fk = (float)k;
        float r = frac(fk * 0.618 + 0.3);
        if (k < 3) {
            farKelp = max(farKelp, Kelp(p, (0.08 + 0.09 * fk) * size.x, size.y * (0.22 + 0.14 * r), 9.0, fk * 1.9));
        } else {
            nearKelp = max(nearKelp, Kelp(p, (0.74 + 0.07 * (fk - 3.0)) * size.x, size.y * (0.34 + 0.18 * r), 15.0, fk * 1.9));
        }
    }
    shadow = max(shadow, farKelp * 0.55);
    shadow = max(shadow, max(rock, nearKelp) * 0.92);
    col = col * (1.0 - shadow) + float3(0.02, 0.08, 0.08) * lip * 0.7;
    return col;
}
)";

void DeepSeaFill(BackdropScene& scene, const ui::Rect& w, double t, bool floating) {
    scene.look[0] = w.x + w.w * 0.62f;
    scene.look[1] = floating ? 0.f : 1.f;
    const uint32_t snow = CountFor(w, 5500.f, 30, 600);
    const uint32_t bubbles = floating ? CountFor(w, 60000.f, 3, 12) : CountFor(w, 30000.f, 8, 60);
    const uint32_t glows = floating ? 0 : CountFor(w, 45000.f, 6, 40);
    scene.sprites.reserve(snow + bubbles + glows);
    for (uint32_t i = 0; i < snow; ++i) {
        const motion::Mote m = motion::SnowAt(w, i, t, 0x5E01u);
        scene.sprites.push_back({m.at, m.radius, Color{0.75f, 0.92f, 0.95f, m.alpha}, SpriteShape::Glow});
    }
    for (uint32_t i = 0; i < glows; ++i) {
        const motion::Mote m = motion::GlowAt(w, i, t, 0x5E02u);
        const Color c = i % 3 == 0 ? Color{0.30f, 0.65f, 1.f, 0.f} : Color{0.25f, 1.f, 0.85f, 0.f};
        scene.sprites.push_back({m.at, m.radius, c.Alpha(0.55f * m.alpha), SpriteShape::Glow});
    }
    for (uint32_t i = 0; i < bubbles; ++i) {
        const motion::Bubble b = motion::BubbleAt(w, i, t, 0x5E03u);
        scene.sprites.push_back({b.at, b.radius, Color{0.70f, 0.95f, 1.f, 0.60f * b.alpha}, SpriteShape::Bubble});
    }
}

// ================================================================================================
// 火山 (2026-12-15 に作り直し: 空も山も無い「溶岩」の絵。熱を表す): 黒ずんだ岩肌 (冷えて固まった溶岩の板) の
// すき間のひび割れが、熱い所ほど赤く光ってゆっくり脈打つ。その中を細い溶岩の流れが 2 本、くねりながら下へ流れる
// (表面を冷えた皮が流れていく。まわりの岩はその光で赤く照らされる)。空気は熱でゆらぐ。粒 = 舞い上がって冷めていく
// 火の粉 (少なめ)。枠は別の絵 kLavaFrame (赤黒い太陽の表面)。
// ================================================================================================
constexpr char kVolcanoHlsl[] = R"(
// 冷えて固まった溶岩の板 (ボロノイ): x = 一番近い点までの距離、y = 2 番目の点まで、z = その板の乱数。
// y - x が小さい所が板の境目 (ひび割れ)。
float3 Plates(float2 q) {
    float2 i = floor(q), f = frac(q);
    float d1 = 8.0, d2 = 8.0, id = 0.0;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            float2 g = float2(x, y);
            float2 o = Hash22(i + g) * 0.80 + 0.10;
            float2 r = g + o - f;
            float d = dot(r, r);
            if (d < d1) {
                d2 = d1;
                d1 = d;
                id = Hash21(i + g + 3.7);
            } else if (d < d2) {
                d2 = d;
            }
        }
    }
    return float3(sqrt(d1), sqrt(d2), id);
}
// 板の座標 (少し歪めて、板の形を不ぞろいに)。板の大きさは約 64 DIP。
float2 PlateSpace(float2 p) {
    float2 q = p / 64.0;
    return q + (float2(Fbm(q * 0.45 + 2.3, 3), Fbm(q * 0.45 + 7.9, 3)) - 0.5) * 0.9;
}
// 溶岩の流れ k の、高さ y での真ん中の x と半分の太さ (DIP)。0 番 (本流) は上から下へ大きくくねりながら流れる。
// 1 番は左下の岩の割れ目から湧き出し、くねって少し流れ、また岩の下へもぐる短い流れ (両端は細くなって消える)。
float2 Channel(int k, float y) {
    float v = y / size.y;
    if (k == 0) return float2(size.x * (0.64 - 0.08 * v) + (Fbm(float2(v * 2.6, 3.1), 4) - 0.5) * size.x * 0.42, 6.0 + 14.0 * Fbm(float2(v * 4.0, 9.2), 3));
    return float2(size.x * 0.22 + (Fbm(float2(v * 3.4, 7.7), 4) - 0.5) * size.x * 0.30, 3.0 + 6.0 * Fbm(float2(v * 6.0, 1.9), 3));
}
// 流れ k がその高さにあるか (0 .. 1。1 番は高さの 45 〜 90 % だけ。端ほど細い)。
float ChannelAlive(int k, float y) {
    float v = y / size.y;
    return k == 0 ? 1.0 : smoothstep(0.45, 0.58, v) * smoothstep(0.90, 0.78, v);
}
// 熱さ (0 .. 1): ゆっくり変わる熱い所と冷えた所 + 溶岩の流れの近く。
float Heat(float2 p) {
    float h = smoothstep(0.44, 0.80, Fbm(p / size.y * 1.6 + float2(time * 0.010, -time * 0.006), 4));
    [unroll] for (int k = 0; k < 2; ++k) {
        float2 c = Channel(k, p.y);
        float d = abs(p.x - c.x) / (c.y * 7.0);
        h = max(h, exp(-d * d) * ChannelAlive(k, p.y));
    }
    return saturate(h);
}
// 熱の色: 暗い赤 → 赤 → 橙 → 黄色。
float3 Glow(float x) {
    return float3(0.45, 0.04, 0.005) * smoothstep(0.0, 0.45, x) + float3(0.55, 0.20, 0.03) * smoothstep(0.35, 0.85, x) +
           float3(0.25, 0.30, 0.12) * smoothstep(0.80, 1.0, x);
}
// 溶岩の色 (温度 0 .. 1): 暗い赤 → 赤橙 → 黄 → 白に近い黄。
float3 LavaRamp(float x) {
    return float3(0.60, 0.050, 0.004) * smoothstep(0.0, 0.40, x) + float3(0.40, 0.30, 0.03) * smoothstep(0.30, 0.80, x) +
           float3(0.0, 0.30, 0.16) * smoothstep(0.80, 1.0, x);
}
// 岩の高さ (だいたい 0 .. 1): 板はひびから盛り上がり、表面は大小の凹凸でごつごつ、小さな気泡の穴 (玄武岩)。
float RockHeight(float2 p, float3 pl) {
    float e = (pl.y - pl.x) * 64.0;
    float plate = smoothstep(0.0, 16.0, e) * (0.50 + 0.25 * pl.z);
    float rough = Fbm(p / 18.0, 5) * 0.50 + Noise(p / 3.2) * 0.12 + Noise(p / 1.4) * 0.05;
    float2 g = p / 5.5;
    float2 gi = floor(g);
    float hole = length(frac(g) - (Hash22(gi) * 0.6 + 0.2));
    float pit = smoothstep(0.20, 0.0, hole) * step(0.70, Hash21(gi + 5.3));
    return plate + rough - pit * 0.22;
}
// 溶岩の流れのまわりの照りと、熱いひびからにじむ光 (粗い場。Sharp が岩の上に足す)。
float3 Field(float2 p) {
    float t = time;
    float2 sh = float2(Noise(p / 45.0 + float2(0.0, t * 1.1)), Noise(p / 45.0 + float2(4.1, t * 0.9))) - 0.5;
    float2 hp = p + sh * 2.5;
    float heat = Heat(hp);
    float3 glow = 0.0;
    float halo = 0.0;
    [unroll] for (int k = 0; k < 2; ++k) {
        float2 c = Channel(k, hp.y);
        float d = abs(hp.x - c.x) / max(c.y * max(ChannelAlive(k, hp.y), 0.05), 1.0);
        halo += exp(-d * d * 0.04) * ChannelAlive(k, hp.y);
    }
    glow += float3(0.45, 0.07, 0.010) * saturate(halo) * 0.32;
    float3 pl = Plates(PlateSpace(hp));
    float e = (pl.y - pl.x) * 64.0;
    float pulse = 0.65 + 0.35 * Noise(float2(pl.z * 37.0, t * 0.35));
    glow += Glow(heat * pulse) * exp(-e * 0.18) * heat * heat * 0.40;
    return glow;
}
// 岩 (凹凸に光を当てる)、ひび割れ、溶岩の流れ (画面の細かさ)。`glow` = 粗い場の照り。
float3 Sharp(float2 p, float3 glow) {
    float t = time;
    float aa = 0.8 / pixelScale;
    float2 sh = float2(Noise(p / 45.0 + float2(0.0, t * 1.1)), Noise(p / 45.0 + float2(4.1, t * 0.9))) - 0.5;
    float2 hp = p + sh * 2.5;
    float heat = Heat(hp);
    float3 pl = Plates(PlateSpace(hp));
    float e = (pl.y - pl.x) * 64.0;  // 板の境目までの、だいたいの距離 (DIP)
    // 岩の面の向き: 高さの、となりのピクセルとの差 (ddx / ddy) から。
    float h = RockHeight(hp, pl);
    float2 grad = float2(ddx(h), ddy(h)) * pixelScale;
    float3 n = normalize(float3(-grad * 18.0, 1.0));
    // 黒っぽい玄武岩。弱く冷たい光が左上から、熱い所の赤い照り返しが下から (上を向く面ほど受ける)。ガラス質の小さなつや。
    float3 albedo = float3(0.070, 0.055, 0.050) * (0.55 + 0.75 * Fbm(hp / 40.0, 3)) * (0.80 + 0.40 * pl.z);
    float3 L = normalize(float3(-0.45, -0.55, 0.70));
    float key = saturate(dot(n, L));
    float3 col = albedo * (float3(0.85, 0.82, 0.92) * key * key + 0.08);
    col += albedo * Glow(heat) * heat * (2.0 + 2.5 * n.z);
    float spec = pow(saturate(dot(n, normalize(L + float3(0.0, 0.0, 1.0)))), 48.0);
    col += float3(0.08, 0.07, 0.07) * spec * (0.4 + 0.6 * Noise(hp / 4.0));
    col += glow;
    // ひび割れ: 冷えた所は深く暗い溝、熱い所ほど太く、奥が黄色く光って脈打つ。
    float pulse = 0.65 + 0.35 * Noise(float2(pl.z * 37.0, t * 0.35));
    float wdt = 0.6 + 1.9 * heat;
    float groove = smoothstep(wdt + 3.0, 0.0, e);
    col *= 1.0 - 0.80 * groove * (1.0 - heat);
    float core = smoothstep(wdt + aa, wdt * 0.2, e);
    float deep = smoothstep(wdt * 0.55, 0.0, e);
    col += LavaRamp(saturate(heat * pulse * 0.85)) * core * heat * (0.45 + 0.9 * heat) + LavaRamp(0.95) * deep * heat * heat * 0.45;
    // 溶岩の流れ: 縁はくっきり。中は歪んだ流れの模様が下へ流れ、真ん中ほど熱く白っぽい。冷えた皮のいかだが浮いて流れ、
    // その継ぎ目は明るく光る。
    [unroll] for (int k = 0; k < 2; ++k) {
        float2 c = Channel(k, hp.y);
        float alive = ChannelAlive(k, hp.y);
        c.y *= max(alive, 0.05);  // (端ほど細い)
        float dx = (hp.x - c.x) / c.y;
        if (abs(dx) < 1.6 && alive > 0.0) {
            float edge = smoothstep(1.0 + aa / c.y, 1.0 - aa / c.y, abs(dx));
            float2 fq = float2((hp.x - c.x) / 14.0 + k * 5.0, (hp.y - t * 9.0) / 18.0);
            float2 wq = fq + (float2(Fbm(fq * 1.3 + 3.1, 3), Fbm(fq * 1.3 + 8.4, 3)) - 0.5) * 1.2;
            float flow = Fbm(wq, 5);
            float crust = smoothstep(0.63, 0.73, flow) * smoothstep(0.30, 0.95, abs(dx));
            float seam = smoothstep(0.56, 0.625, flow) * (1.0 - smoothstep(0.625, 0.68, flow)) * smoothstep(0.30, 0.95, abs(dx));
            float temp = saturate(1.0 - dx * dx * 0.75 + (flow - 0.5) * 0.55);
            float3 molten = LavaRamp(temp) * (0.85 + 0.30 * Noise(wq * 6.0 + t * 0.5));
            float3 raft = float3(0.060, 0.030, 0.022) * (0.5 + 0.9 * Noise(hp / 1.8)) + float3(0.10, 0.012, 0.002);
            float3 lava = lerp(molten, raft, crust * 0.92) + LavaRamp(0.85) * seam * 0.45;
            col = lerp(col, lava, edge * alive);
        }
    }
    return col;
}
)";

void VolcanoFill(BackdropScene& scene, const ui::Rect& w, double t, bool floating) {
    // 火の粉: 下から舞い上がって冷めていく (少なめ。熱の空気に乗って揺れる)。
    const uint32_t embers = floating ? CountFor(w, 14000.f, 8, 90) : CountFor(w, 7000.f, 20, 280);
    scene.sprites.reserve(embers);
    for (uint32_t i = 0; i < embers; ++i) {
        const motion::Ember e = motion::EmberAt(w, i, t, 0x7A01u, {w.x + w.w * 0.5f, w.y + w.h}, 0.f);
        if (e.alpha <= 0.01f) continue;
        BackdropSprite b;
        b.at = e.at;
        b.radius = e.radius;
        b.color = motion::EmberColor(e.heat).Alpha(e.alpha * (0.30f + 0.60f * e.heat));
        const float speed = std::sqrt(e.velocity.x * e.velocity.x + e.velocity.y * e.velocity.y);
        if (speed > 60.f && e.heat > 0.5f) {  // 速くて熱い粒は、動いた跡が尾に見える
            b.shape = SpriteShape::Streak;
            b.tail = {-e.velocity.x * 0.06f, -e.velocity.y * 0.06f};
            b.radius *= 0.8f;
        } else {
            b.shape = SpriteShape::Glow;
        }
        scene.sprites.push_back(b);
    }
}

// ================================================================================================
// 火山の枠 (2026-12-15): 赤黒い太陽の表面 (粒状斑)。小さな対流の細胞がゆっくり湧き返り、細胞の真ん中は赤から橙に
// 光り、細胞のすき間も暗い赤に光る (いつも赤く光る: 2026-12-15 ユーザーの希望)。大きな明るさのむらと、ゆっくり動く
// 暗い斑点 (黒点のような所)。パネルの縁の帯と
// ウィンドウの縁にだけ描く (Explore.cpp)。
// ================================================================================================
constexpr char kLavaFrameHlsl[] = R"(
float3 Field(float2 p) {
    float t = time;
    // 粒状斑: 不ぞろいにうねる対流の細胞 (約 13 DIP) が、ゆっくり湧き返る。
    float2 q = p / 13.0;
    q += (float2(Noise(p / 24.0 + t * 0.12), Noise(p / 24.0 + 9.1 - t * 0.10)) - 0.5) * 0.95;
    float2 i = floor(q), f = frac(q);
    float d1 = 8.0, d2 = 8.0, id = 0.0;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            float2 g = float2(x, y);
            float2 h = Hash22(i + g);
            float2 o = 0.5 + 0.38 * sin(t * (0.30 + 0.25 * h.yx) + 6.2831 * h);
            float2 r = g + o - f;
            float d = dot(r, r);
            if (d < d1) {
                d2 = d1;
                d1 = d;
                id = Hash21(i + g);
            } else if (d < d2) {
                d2 = d;
            }
        }
    }
    float lane = smoothstep(0.0, 0.40, sqrt(d2) - sqrt(d1));
    float cell = saturate(1.0 - sqrt(d1) * 0.85);
    float gran = lerp(0.25, 1.0, cell * lane) * (0.55 + 0.45 * Hash21(float2(id * 91.0, 3.0)));
    float fine = 0.78 + 0.40 * Fbm(p / 2.4 + float2(t * 0.25, -t * 0.18), 3);  // 細胞の中の細かな模様
    float big = Fbm(p / 80.0 + float2(t * 0.020, -t * 0.012), 3);           // 大きなむら
    float spot = smoothstep(0.70, 0.80, Fbm(p / 150.0 - float2(t * 0.008, t * 0.005), 3));
    float flick = 0.88 + 0.12 * Noise(float2(id * 50.0, t * 0.8));
    float v = gran * fine * (0.55 + 0.8 * big) * (1.0 - 0.45 * spot) * flick;
    // いつも赤く光る: 一番暗い所 (細胞のすき間・暗い斑点) でも暗い赤。明るい所ほど橙から黄色。
    return float3(0.30, 0.020, 0.002) + float3(0.55, 0.06, 0.008) * smoothstep(0.10, 0.60, v) + float3(0.40, 0.20, 0.03) * smoothstep(0.50, 0.95, v) +
           float3(0.15, 0.15, 0.06) * smoothstep(0.90, 1.20, v);
}
float3 Sharp(float2 p, float3 col) { return col; }
)";

void NoParticles(BackdropScene&, const ui::Rect&, double, bool) {}

}  // namespace

const editor::w::MovingLook kSpace{"space", kSpaceHlsl, 0.35f, &SpaceFill};
const editor::w::MovingLook kDeepSea{"deep_sea", kDeepSeaHlsl, 0.4f, &DeepSeaFill};
const editor::w::MovingLook kVolcano{"volcano", kVolcanoHlsl, 0.45f, &VolcanoFill};
const editor::w::MovingLook kLavaFrame{"lava_frame", kLavaFrameHlsl, 1.0f, &NoParticles};

}  // namespace rm::theme_explore::scenes
