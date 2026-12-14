// 絵の仕上げ: PostEffects.h を見ること。式は PostMath.h (CPU の同じもの) と合わせる。

#include "rm_engine/space3d/runtime/PostEffects.h"

#include "base/Log.h"
#include "rm_engine/space3d/runtime/Motion.h"
#include "rm_engine/space3d/runtime/SkyShader.h"
#include "rm_engine/space3d/runtime/View.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

namespace rm::space3d {

namespace {

// (kColorHlsl の ToScreen / ToLinear の後に置く。SAMPLES はテキストの頭で決める)
constexpr char kPostHlsl[] = R"(
cbuffer Post : register(b0) {
    float4 postTone;   // x: トーンマップ (0 なし、1 ニュートラル、2 ACES)、y: 手で決めた明るさの倍率 (2^EV)、z: 1 = 自動露出の EV を掛ける
    float4 postAuto;   // x: dt (秒)、y: 最小の EV、z: 最大の EV、w: 1 = 前の EV が無い (すぐ合わせる)
    float4 postAuto2;  // x: 暗さに慣れる速さ、y: まぶしさに慣れる速さ、z: 明るさの絵の最後のミップ、w: 明るさの絵の 1 テクセル (uv)
    float4 postBloom;  // rgb: ブルームに掛ける色 x 強さ (0: 足さない)、w: しきい値
    float4 postBloom2; // x: しきい値のやわらかさ (割合)
    float4 postGrade;  // rgb: 白の釣り合い x 色を掛ける、w: コントラスト
    float4 postGrade2; // x: 彩度、y: ビネットの強さ、z: ビネットの指数 (VignettePower)、w: 絵の横 / 縦
    float4 postVignette; // rgb: ビネットの色 (線形)、w: 色の表の強さ (0: 使わない)
    float4 postLut;    // xyz: 色の表の端 (DOMAIN_MIN)、w: 色の表の 1 辺の点の数
    float4 postLut2;   // xyz: 1 / (DOMAIN_MAX - DOMAIN_MIN)
    float4 postFxaa;   // xy: 絵の 1 ピクセル (uv)
    float4 postDof;    // x: 1 = 被写界深度を使う、y: ピントの距離、z: ピントの合う幅、w: 1 = 手前もぼかす
    float4 postDof2;   // x: 一番大きいぼけの半径 (半分の絵のピクセル)、y: ... (絵のピクセル)、zw: 絵の大きさ
    float4x4 postInvProj;  // クリップ -> 目 (深度から距離を戻す)
    float4 postMotion;     // x: 1 = 動きのブレを使う、y: 動きに掛ける数 (MotionScale)、z: 一番長いブレ (ピクセル)
    float4x4 postInvViewProj;   // クリップ -> ワールド (今のフレーム)
    float4x4 postPrevViewProj;  // ワールド -> クリップ (前のフレーム。TAA の揺らしなし)
    float4x4 postNowViewProj;   // ワールド -> クリップ (今のフレーム。TAA の揺らしなし: 速度)
    float4 postTaa;             // x: 1 = TAA、y: くっきり (taaSharpness)、z: 1 = 前の絵がある、w: 1 = 速度の絵を見せる (確かめ用)
    float4 postMotion2;         // x: 1 = カメラの動きでもブレる
};
// ブルームの段ごと (BloomDownPS / BloomUpPS)。
cbuffer BloomStep : register(b1) {
    float4 bloomStep;  // xy: 読む絵の 1 テクセル (uv)、z: 1 = 最初の段 (露出を掛けてしきい値)
};
#if SAMPLES > 1
Texture2DMS<float4, SAMPLES> hdr : register(t0);
#else
Texture2D<float4> hdr : register(t0);
#endif
Texture2D<float> evNow : register(t1);     // 1 x 1: 自動露出の EV
Texture2D<float4> source : register(t2);   // 1 サンプルの HDR (自動露出が読む)
Texture2D<float> lumMap : register(t3);    // log2 の明るさ (ミップマップ)
Texture2D<float> evBefore : register(t4);  // 1 x 1: 前のフレームの EV
Texture2D<float4> bloomMap : register(t5);  // ブルームの一番大きい段 (1/2)
Texture2D<float4> bloomFrom : register(t6); // ブルームの段が読む絵
Texture3D<float4> lutMap : register(t7);    // 色の表 (.cube)
#if SAMPLES > 1
Texture2DMS<float, SAMPLES> sceneDepth : register(t8);  // 場面の深度
float DepthAt(int2 p) { return sceneDepth.Load(p, 0); }
#else
Texture2D<float> sceneDepth : register(t8);
float DepthAt(int2 p) { return sceneDepth.Load(int3(p, 0)); }
#endif
Texture2D<float4> dofMap : register(t9);    // ぼかした色 (半分の大きさ)
// 速度の絵 (Velocity.h。絵の uv で、前のフレームの場所から今の場所への動き)。MSAA のときは最初のサンプルを読む。
#if SAMPLES > 1
Texture2DMS<float2, SAMPLES> velocityMap : register(t10);
float2 VelocityAt(int2 p) { return velocityMap.Load(p, 0); }
#else
Texture2D<float2> velocityMap : register(t10);
float2 VelocityAt(int2 p) { return velocityMap.Load(int3(p, 0)); }
#endif
SamplerState linearClamp : register(s0);

static const float kNeutralStart = 0.76;
static const float kMiddleGray = 0.18;
static const float kDarkestLuminance = 1e-4;

struct FullOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
FullOut FullVS(uint id : SV_VertexID) {
    FullOut o;
    float2 p = float2((id << 1) & 2, id & 2);
    o.uv = p;  // (絵の中は 0 .. 1)
    o.pos = float4(p * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

// PostMath.cpp の Neutral / AcesTone / ToneMap と同じ。
float3 NeutralTone(float3 c) {
    float peak = max(c.r, max(c.g, c.b));
    if (peak < kNeutralStart) return c;
    const float d = 1 - kNeutralStart;
    float newPeak = 1 - d * d / (peak + d - kNeutralStart);
    c *= newPeak / peak;
    float g = 1 - 1 / (0.15 * (peak - newPeak) + 1);
    return lerp(c, newPeak.xxx, g);
}
float3 AcesTone(float3 v) {
    v = max(v, 0) * 0.6;
    return saturate((v * (2.51 * v + 0.03)) / (v * (2.43 * v + 0.59) + 0.14));
}
float3 ToneMap(float3 c, float curve) {
    c = max(c, 0);
    if (curve > 1.5) return AcesTone(c);
    if (curve > 0.5) return saturate(NeutralTone(c));
    return saturate(c);
}
float Luminance(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

// 絵のピクセル p の、目からの距離 (深度と射影の逆行列から)。
float DistanceAt(int2 p) {
    p = clamp(p, int2(0, 0), int2(postDof2.zw) - 1);
    float2 uv = (p + 0.5) / postDof2.zw;
    float4 v = mul(postInvProj, float4(uv.x * 2 - 1, 1 - uv.y * 2, DepthAt(p), 1));
    return length(v.xyz / v.w);
}
// 絵の場所 uv (深度 depth) の、カメラの動きだけの速度 (絵の uv。前のフレームの場所から今の場所へ)。深度と揺らした射影の逆行列で
// 世界の場所を戻し、揺らしの無い今のカメラと前のカメラで映す (TAA の揺らしは動きに入らない)。
float2 CameraVelocity(float2 uv, float depth) {
    const float4 world = mul(postInvViewProj, float4(uv.x * 2 - 1, 1 - uv.y * 2, depth, 1));
    if (abs(world.w) < 1e-12) return 0;
    const float4 at = float4(world.xyz / world.w, 1);
    const float4 now = mul(postNowViewProj, at), before = mul(postPrevViewProj, at);
    if (now.w <= 1e-5 || before.w <= 1e-5) return 0;
    return (now.xy / now.w - before.xy / before.w) * float2(0.5, -0.5);
}
// 速度の絵の、カメラの分 (絵全体。そのあとレンダラーが動いた物を上に描く)。
float2 CameraVelocityPS(FullOut i) : SV_Target {
    const int2 p = int2(i.pos.xy);
    return CameraVelocity((p + 0.5) / postDof2.zw, DepthAt(p));
}

// PostMath.cpp の DofAmount と同じ (ピントからどれだけ外れているか: 0..1)。
float DofAmount(float distance) {
    float halfRange = max(postDof.z, 0) * 0.5;
    float farEdge = postDof.y + halfRange, nearEdge = max(postDof.y - halfRange, 0);
    if (distance > farEdge) return saturate((distance - farEdge) / max(postDof.y, 0.01));
    if (postDof.w > 0.5 && distance < nearEdge) return saturate((nearEdge - distance) / max(nearEdge, 0.01));
    return 0;
}

// 露出 (手で決めた倍率 x 自動の EV)。
float Exposure() {
    float scale = postTone.y;
    if (postTone.z > 0.5) scale *= exp2(evNow.Load(int3(0, 0, 0)));
    return scale;
}

// PostMath.cpp の Grade と同じ (色の調整: 掛ける色・コントラスト・彩度)。
float3 Grade(float3 c) {
    c = max(c, 0) * postGrade.rgb;
    c = kMiddleGray * pow(max(c, 1e-10) / kMiddleGray, postGrade.w);
    float l = Luminance(c);
    return max(l + (c - l) * postGrade2.x, 0);
}
// サンプル 1 つ: 露出 + ブルーム -> 色の調整 -> トーンマップ -> ビネット -> 色の表 (線形の 0..1)。
float3 FinishOne(float3 c, float3 glow, float scale, float vignette) {
    float3 t = ToneMap(Grade(max(c, 0) * scale + glow), postTone.x);
    t = lerp(t, postVignette.rgb, vignette);
    if (postVignette.w > 0) {
        float3 screen = ToScreen(t);
        float n = postLut.w;
        float3 at = saturate((screen - postLut.xyz) * postLut2.xyz) * ((n - 1) / n) + 0.5 / n;
        float3 table = lutMap.SampleLevel(linearClamp, at, 0).rgb;
        t = ToLinear(saturate(lerp(screen, table, postVignette.w)));
    }
    return t;
}

// TAA の後のくっきり (kPostHlsl3)・動きのブレ (kPostHlsl4)。
float3 TaaSharpen(int2 p, float3 c);
float3 MotionBlurAt(int2 p, out float amount);

float4 FinishPS(FullOut i) : SV_Target {
    if (postTaa.w > 0.5) {  // 確かめ用: 速度の絵 (ピクセルの動き。止まっている所は灰色、右へ +赤、下へ +緑。32 ピクセルで端)
        const float2 v = VelocityAt(int2(i.pos.xy)) * postDof2.zw;
        return float4(saturate(float3(0.5 + v / 64, 0.5)), 1);
    }
    float scale = Exposure();
    // ブルーム (露出を掛けた後の明るさで取り出したもの): どのサンプルにも同じだけ足す。
    float3 glow = dot(postBloom.rgb, 1) > 0 ? bloomMap.SampleLevel(linearClamp, i.uv, 0).rgb * postBloom.rgb : 0;
    // ビネット (PostMath.cpp の VignetteAmount と同じ)。
    float vignette = 0;
    if (postGrade2.y > 0) {
        float2 d = (i.uv - 0.5) * 2 * float2(postGrade2.w, 1);
        vignette = postGrade2.y * pow(saturate(length(d) / sqrt(postGrade2.w * postGrade2.w + 1)), postGrade2.z);
    }
    int2 p = int2(i.pos.xy);
    // 被写界深度: ピントから外れた点ほど、ぼかした色に置き換える (どのサンプルも同じだけ)。
    float3 blurred = 0;
    float blurMix = 0;
    if (postDof.x > 0.5) {
        blurMix = smoothstep(0.5, 2, DofAmount(DistanceAt(p)) * postDof2.y);
        blurred = dofMap.SampleLevel(linearClamp, i.uv, 0).rgb;
    }
    // 動きのブレ: 速度の絵に沿って、1 サンプルの HDR (source) を読む (MotionBlurAt。物ごと・カメラ)。
    float3 moving = 0;
    float moveMix = 0;
    if (postMotion.x > 0.5) moving = MotionBlurAt(p, moveMix);
    float4 sum = 0;
#if SAMPLES > 1
    [unroll] for (int s = 0; s < SAMPLES; ++s) {
        float4 c = hdr.Load(p, s);
        float3 v = lerp(lerp(max(c.rgb, 0), blurred, blurMix), moving, moveMix);
        sum += float4(FinishOne(v, glow, scale, vignette), c.a);
    }
    sum /= SAMPLES;
#else
    float4 c = hdr.Load(int3(p, 0));
    if (postTaa.x > 0.5 && postTaa.y > 0) c.rgb = TaaSharpen(p, max(c.rgb, 0));
    float3 v = lerp(lerp(max(c.rgb, 0), blurred, blurMix), moving, moveMix);
    sum = float4(FinishOne(v, glow, scale, vignette), c.a);
#endif
    return float4(ToScreen(sum.rgb), saturate(sum.a));
}

)";
// (続き。1 つのリテラルは 16 KB まで)
constexpr char kPostHlsl2[] = R"(
// 被写界深度 1: 半分の大きさへ縮め、a にぼけの割合 (DofAmount) を入れる (source: 1 サンプルの HDR)。
float4 DofDownPS(FullOut i) : SV_Target {
    int2 p = int2(i.pos.xy) * 2;
    float3 c = 0;
    float amount = 0;
    [unroll] for (int k = 0; k < 4; ++k) {
        int2 at = min(p + int2(k & 1, k >> 1), int2(postDof2.zw) - 1);
        c += max(source.Load(int3(at, 0)).rgb, 0);
        amount += DofAmount(DistanceAt(at));
    }
    return float4(c * 0.25, amount * 0.25);
}
// 被写界深度 2: 円の中の 24 か所 (黄金角のらせん) を集める。その点のぼけが届く所 (ぼけの半径 >= 距離) だけを数える
// (ピントの合った手前の物の色が、ぼけた奥へにじまない)。bloomFrom: 縮めた絵。
float4 DofBlurPS(FullOut i) : SV_Target {
    float2 size = max(floor((postDof2.zw + 1) * 0.5), 1);
    float2 at = floor(i.pos.xy) + 0.5;
    float4 center = bloomFrom.SampleLevel(linearClamp, at / size, 0);
    float maxRadius = postDof2.x;
    float3 sum = center.rgb;
    float total = 1;
    [unroll] for (int k = 0; k < 24; ++k) {
        float r = sqrt((k + 0.5) / 24) * maxRadius;
        float angle = k * 2.3999632;
        float2 o = float2(cos(angle), sin(angle)) * r;
        float4 s = bloomFrom.SampleLevel(linearClamp, (at + o) / size, 0);
        float w = saturate(s.a * maxRadius - r + 1);
        sum += s.rgb * w;
        total += w;
    }
    return float4(sum / total, center.a);
}

// FXAA (3.11 の形。source: 仕上げた 1 サンプルの絵、sRGB の値)。明るさの差の大きいふちを見つけ、ふちに沿って両側へ
// 端を探し、端からの距離でふちに垂直な向きへ少しずらして読む。小さな点 (1 ピクセルの光) は、まわりの平均へ寄せる。
float FxaaLuma(float2 uv) { return dot(source.SampleLevel(linearClamp, uv, 0).rgb, float3(0.299, 0.587, 0.114)); }
float4 FxaaPS(FullOut i) : SV_Target {
    const float2 px = postFxaa.xy;
    const float2 uv = (floor(i.pos.xy) + 0.5) * px;
    float4 center = source.SampleLevel(linearClamp, uv, 0);
    float lumaM = dot(center.rgb, float3(0.299, 0.587, 0.114));
    float lumaD = FxaaLuma(uv + float2(0, -px.y)), lumaU = FxaaLuma(uv + float2(0, px.y));
    float lumaL = FxaaLuma(uv + float2(-px.x, 0)), lumaR = FxaaLuma(uv + float2(px.x, 0));
    float lumaMin = min(lumaM, min(min(lumaD, lumaU), min(lumaL, lumaR)));
    float lumaMax = max(lumaM, max(max(lumaD, lumaU), max(lumaL, lumaR)));
    float range = lumaMax - lumaMin;
    if (range < max(0.0312, lumaMax * 0.125)) return center;  // ふちではない
    float lumaDL = FxaaLuma(uv + float2(-px.x, -px.y)), lumaUR = FxaaLuma(uv + float2(px.x, px.y));
    float lumaUL = FxaaLuma(uv + float2(-px.x, px.y)), lumaDR = FxaaLuma(uv + float2(px.x, -px.y));
    float lumaDU = lumaD + lumaU, lumaLR = lumaL + lumaR;
    float cornersL = lumaDL + lumaUL, cornersD = lumaDL + lumaDR, cornersR = lumaDR + lumaUR, cornersU = lumaUR + lumaUL;
    float edgeH = abs(-2 * lumaL + cornersL) + abs(-2 * lumaM + lumaDU) * 2 + abs(-2 * lumaR + cornersR);
    float edgeV = abs(-2 * lumaU + cornersU) + abs(-2 * lumaM + lumaLR) * 2 + abs(-2 * lumaD + cornersD);
    bool horizontal = edgeH >= edgeV;
    float luma1 = horizontal ? lumaD : lumaL, luma2 = horizontal ? lumaU : lumaR;
    float gradient1 = luma1 - lumaM, gradient2 = luma2 - lumaM;
    bool steep1 = abs(gradient1) >= abs(gradient2);
    float gradientScaled = 0.25 * max(abs(gradient1), abs(gradient2));
    float stepLength = horizontal ? px.y : px.x;
    float lumaAverage;
    if (steep1) {
        stepLength = -stepLength;
        lumaAverage = 0.5 * (luma1 + lumaM);
    } else {
        lumaAverage = 0.5 * (luma2 + lumaM);
    }
    float2 edgeUv = uv;
    if (horizontal) edgeUv.y += stepLength * 0.5; else edgeUv.x += stepLength * 0.5;
    float2 offset = horizontal ? float2(px.x, 0) : float2(0, px.y);
    float2 uv1 = edgeUv - offset, uv2 = edgeUv + offset;
    float end1 = FxaaLuma(uv1) - lumaAverage, end2 = FxaaLuma(uv2) - lumaAverage;
    bool reached1 = abs(end1) >= gradientScaled, reached2 = abs(end2) >= gradientScaled;
    if (!reached1) uv1 -= offset;
    if (!reached2) uv2 += offset;
    const float steps[12] = {1, 1, 1, 1, 1, 1.5, 2, 2, 2, 2, 4, 8};
    [loop] for (int k = 2; k < 12 && !(reached1 && reached2); ++k) {
        if (!reached1) end1 = FxaaLuma(uv1) - lumaAverage;
        if (!reached2) end2 = FxaaLuma(uv2) - lumaAverage;
        reached1 = abs(end1) >= gradientScaled;
        reached2 = abs(end2) >= gradientScaled;
        if (!reached1) uv1 -= offset * steps[k];
        if (!reached2) uv2 += offset * steps[k];
    }
    float distance1 = horizontal ? uv.x - uv1.x : uv.y - uv1.y;
    float distance2 = horizontal ? uv2.x - uv.x : uv2.y - uv.y;
    bool nearer1 = distance1 < distance2;
    float edgeOffset = -min(distance1, distance2) / (distance1 + distance2) + 0.5;
    bool centerSmaller = lumaM < lumaAverage;
    if (((nearer1 ? end1 : end2) < 0) == centerSmaller) edgeOffset = 0;  // (端の向きが合わない)
    // 1 ピクセルの細かいもの: まわりの平均との差で寄せる。
    float around = (2 * (lumaDU + lumaLR) + cornersL + cornersR) / 12;
    float sub = saturate(abs(around - lumaM) / range);
    sub = (-2 * sub + 3) * sub * sub;
    float finalOffset = max(edgeOffset, sub * sub * 0.75);
    float2 at = uv;
    if (horizontal) at.y += finalOffset * stepLength; else at.x += finalOffset * stepLength;
    return float4(source.SampleLevel(linearClamp, at, 0).rgb, center.a);
}

// 明るさの絵の 1 テクセルに、元の絵の 4 か所の log2 の明るさの平均。
float LumPS(FullOut i) : SV_Target {
    float t = postAuto2.w * 0.25;
    float l = 0;
    [unroll] for (int k = 0; k < 4; ++k) {
        float2 o = float2((k & 1) ? t : -t, (k & 2) ? t : -t);
        float3 c = source.SampleLevel(linearClamp, i.uv + o, 0).rgb;
        l += log2(max(Luminance(max(c, 0)), kDarkestLuminance));
    }
    return l * 0.25;
}

// PostMath.cpp の BloomPart と同じ (やわらかいしきい値)。
float BloomPart(float brightness, float threshold, float knee) {
    if (!(brightness > 0)) return 0;
    threshold = max(threshold, 0);
    float k = threshold * saturate(knee) + 1e-5;
    float soft = clamp(brightness - threshold + k, 0, 2 * k);
    soft = soft * soft / (4 * k);
    return saturate(max(soft, brightness - threshold) / brightness);
}
float3 BloomTap(float2 uv) { return max(bloomFrom.SampleLevel(linearClamp, uv, 0).rgb, 0); }
// 13 か所を読んで 1/2 に縮める (重なる 4 つの 2 x 2 の箱と真ん中の箱)。最初の段は箱ごとに明るさで重みを付けて
// (1 / (1 + 明るさ))、明るい 1 点がちらつかないようにし、露出を掛けてしきい値で光を取り出す。
float4 BloomDownPS(FullOut i) : SV_Target {
    float2 t = bloomStep.xy;
    float2 uv = i.uv;
    float3 a = BloomTap(uv + t * float2(-2, -2)), b = BloomTap(uv + t * float2(0, -2)), c = BloomTap(uv + t * float2(2, -2));
    float3 d = BloomTap(uv + t * float2(-1, -1)), e = BloomTap(uv + t * float2(1, -1));
    float3 f = BloomTap(uv + t * float2(-2, 0)), g = BloomTap(uv), h = BloomTap(uv + t * float2(2, 0));
    float3 j = BloomTap(uv + t * float2(-1, 1)), k = BloomTap(uv + t * float2(1, 1));
    float3 l = BloomTap(uv + t * float2(-2, 2)), m = BloomTap(uv + t * float2(0, 2)), n = BloomTap(uv + t * float2(2, 2));
    float3 box[5] = {(d + e + j + k) * 0.25, (a + b + f + g) * 0.25, (b + c + g + h) * 0.25, (f + g + l + m) * 0.25, (g + h + m + n) * 0.25};
    const float part[5] = {0.5, 0.125, 0.125, 0.125, 0.125};
    float3 sum = 0;
    if (bloomStep.z > 0.5) {
        float scale = Exposure(), total = 0;
        [unroll] for (int q = 0; q < 5; ++q) {
            float3 v = box[q] * scale;
            float w = part[q] / (1 + Luminance(v));
            sum += v * w;
            total += w;
        }
        sum /= max(total, 1e-6);
        float bright = max(sum.r, max(sum.g, sum.b));
        sum *= BloomPart(bright, postBloom.w, postBloom2.x);
    } else {
        [unroll] for (int q = 0; q < 5; ++q) sum += box[q] * part[q];
    }
    return float4(sum, 1);
}
// 1 つ小さい段を 3 x 3 のテントで広げる (ブレンドが、この段の値と「広がり」の割合で混ぜる)。
float4 BloomUpPS(FullOut i) : SV_Target {
    float2 t = bloomStep.xy;
    float3 s = BloomTap(i.uv) * 4;
    s += (BloomTap(i.uv + float2(-t.x, 0)) + BloomTap(i.uv + float2(t.x, 0)) + BloomTap(i.uv + float2(0, -t.y)) + BloomTap(i.uv + float2(0, t.y))) * 2;
    s += BloomTap(i.uv + float2(-t.x, -t.y)) + BloomTap(i.uv + float2(t.x, -t.y)) + BloomTap(i.uv + float2(-t.x, t.y)) + BloomTap(i.uv + float2(t.x, t.y));
    return float4(s / 16, 1);
}

// PostMath.cpp の TargetEv / AdaptEv と同じ。
float AdaptPS(FullOut i) : SV_Target {
    float average = lumMap.Load(int3(0, 0, (int)postAuto2.z));
    float target = clamp(log2(kMiddleGray) - average, postAuto.y, postAuto.z);
    if (postAuto.w > 0.5 || postAuto.x <= 0) return target;
    float before = evBefore.Load(int3(0, 0, 0));
    float speed = max(target > before ? postAuto2.x : postAuto2.y, 0);
    return before + (target - before) * (1 - exp(-postAuto.x * speed));
}
)";

// (続き。TAA と物ごとの動きのブレ: Motion.h。数は Motion.h と同じ)
constexpr char kPostHlsl3[] = R"(
Texture2D<float4> taaHistory : register(t11);  // 前のフレームの TAA の絵 (1 サンプルの HDR)
#if SAMPLES > 1
float4 HdrAt(int2 p) { return hdr.Load(p, 0); }
#else
float4 HdrAt(int2 p) { return hdr.Load(int3(p, 0)); }
#endif
static const float kTaaStill = 0.1;
static const float kTaaMoving = 0.35;
static const float kTaaFastPixels = 8;
static const float kTaaBoxScale = 1.25;  // 範囲の箱の半分の幅 = 散らばり x これ
float3 ToYCoCg(float3 c) { return float3(dot(c, float3(0.25, 0.5, 0.25)), dot(c, float3(0.5, 0, -0.5)), dot(c, float3(-0.25, 0.5, -0.25))); }
float3 FromYCoCg(float3 c) { return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z); }
float3 TaaCompress(float3 c) { return c / (1 + max(Luminance(c), 0)); }
float3 TaaExpand(float3 c) { return c / max(1 - Luminance(c), 1e-4); }
float3 ClipToBox(float3 h, float3 center, float3 extent) {
    const float3 v = h - center;
    const float3 a = abs(v) / max(extent, 1e-6);
    const float m = max(a.x, max(a.y, a.z));
    return m > 1 ? center + v / m : h;
}
// 前の絵を Catmull-Rom で読む (5 か所の双線形。双線形 1 回よりぼけない)。
float3 HistoryAt(float2 uv) {
    const float2 size = postDof2.zw;
    const float2 at = uv * size;
    const float2 center = floor(at - 0.5) + 0.5;
    const float2 f = at - center;
    const float2 w0 = f * (-0.5 + f * (1 - 0.5 * f));
    const float2 w1 = 1 + f * f * (-2.5 + 1.5 * f);
    const float2 w2 = f * (0.5 + f * (2 - 1.5 * f));
    const float2 w3 = f * f * (-0.5 + 0.5 * f);
    const float2 w12 = w1 + w2;
    const float2 t0 = (center - 1) / size, t3 = (center + 2) / size, t12 = (center + w2 / w12) / size;
    float3 c = taaHistory.SampleLevel(linearClamp, float2(t12.x, t0.y), 0).rgb * (w12.x * w0.y);
    c += taaHistory.SampleLevel(linearClamp, float2(t0.x, t12.y), 0).rgb * (w0.x * w12.y);
    c += taaHistory.SampleLevel(linearClamp, t12, 0).rgb * (w12.x * w12.y);
    c += taaHistory.SampleLevel(linearClamp, float2(t3.x, t12.y), 0).rgb * (w3.x * w12.y);
    c += taaHistory.SampleLevel(linearClamp, float2(t12.x, t3.y), 0).rgb * (w12.x * w3.y);
    const float total = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return max(c / total, 0);
}
// TAA: 揺らして描いた今の絵 (hdr) と前の TAA の絵を混ぜる。前の絵は、まわり 3 x 3 の今の色の範囲 (YCoCg・明るい点は丸めて)
// に収め (ゴーストを消す)、速く動いた所ほど今の絵を多く混ぜる。速度は 3 x 3 の一番手前の点のもの (動く物のふちが残らない)。
float4 TaaPS(FullOut i) : SV_Target {
    const int2 p = int2(i.pos.xy);
    const int2 last = int2(postDof2.zw) - 1;
    const float4 now = HdrAt(p);
    const float3 current = max(now.rgb, 0);
    if (postTaa.z < 0.5) return float4(current, now.a);
    float3 m1 = 0, m2 = 0;
    float closest = 2;
    int2 nearest = p;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            const int2 q = clamp(p + int2(x, y), int2(0, 0), last);
            const float3 c = ToYCoCg(TaaCompress(max(HdrAt(q).rgb, 0)));
            m1 += c;
            m2 += c * c;
            const float d = DepthAt(q);
            if (d < closest) {
                closest = d;
                nearest = q;
            }
        }
    }
    const float2 v = VelocityAt(nearest);
    const float2 beforeUv = i.uv - v;
    if (any(beforeUv < 0) || any(beforeUv > 1)) return float4(current, now.a);  // (前は絵の外: 今の絵だけ)
    const float3 mean = m1 / 9;
    const float3 sigma = sqrt(max(m2 / 9 - mean * mean, 0));
    const float3 history = FromYCoCg(ClipToBox(ToYCoCg(TaaCompress(HistoryAt(beforeUv))), mean, sigma * kTaaBoxScale));
    const float w = lerp(kTaaStill, kTaaMoving, saturate(length(v * postDof2.zw) / kTaaFastPixels));
    return float4(TaaExpand(max(lerp(history, TaaCompress(current), w), 0)), now.a);
}
// TAA の後のくっきり (仕上げ: postTaa.y)。上下左右との差を足し、まわりの範囲に収める (輪が出ない)。
float3 TaaSharpen(int2 p, float3 c) {
    const int2 last = int2(postDof2.zw) - 1;
    const float3 a = max(HdrAt(clamp(p + int2(-1, 0), 0, last)).rgb, 0), b = max(HdrAt(clamp(p + int2(1, 0), 0, last)).rgb, 0);
    const float3 d = max(HdrAt(clamp(p + int2(0, -1), 0, last)).rgb, 0), e = max(HdrAt(clamp(p + int2(0, 1), 0, last)).rgb, 0);
    const float3 low = min(c, min(min(a, b), min(d, e))), high = max(c, max(max(a, b), max(d, e)));
    return clamp(c + (c - (a + b + d + e) * 0.25) * postTaa.y * 2, low, high);
}
)";

// (続き。物ごとの動きのブレ: 速度の絵を 16 x 16 の四角ごとにまとめ、ブレの向きと長さを決める。McGuire の作り方)
constexpr char kPostHlsl4[] = R"(
Texture2D<float2> motionTiles : register(t12);  // 四角ごとの一番長い動き (ピクセル)。MotionTilePS / MotionNeighborPS
static const int kMotionTile = 16;               // Motion.h と同じ
// 点 p のブレの動き (ピクセル。1/60 秒にそろえ、一番長いブレで切る)。「カメラの動きでもブレる」が切: カメラの分を引く。
float2 BlurVelocity(int2 p) {
    p = clamp(p, int2(0, 0), int2(postDof2.zw) - 1);
    float2 v = VelocityAt(p);
    if (postMotion2.x < 0.5) v -= CameraVelocity((p + 0.5) / postDof2.zw, DepthAt(p));
    v *= postDof2.zw * postMotion.y;
    const float len = length(v);
    return len > postMotion.z ? v * (postMotion.z / len) : v;
}
// 四角 (kMotionTile x kMotionTile) の中で一番長い動き。
float2 MotionTilePS(FullOut i) : SV_Target {
    const int2 first = int2(i.pos.xy) * kMotionTile;
    float2 best = 0;
    float bestLen = 0;
    for (int y = 0; y < kMotionTile; ++y) {
        for (int x = 0; x < kMotionTile; ++x) {
            const float2 v = BlurVelocity(first + int2(x, y));
            const float l = dot(v, v);
            if (l > bestLen) {
                bestLen = l;
                best = v;
            }
        }
    }
    return best;
}
// まわり 3 x 3 の四角で一番長い動き (となりの四角から伸びてくるブレも拾う)。
float2 MotionNeighborPS(FullOut i) : SV_Target {
    const int2 p = int2(i.pos.xy);
    uint w, h;
    motionTiles.GetDimensions(w, h);
    float2 best = 0;
    float bestLen = 0;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            const float2 v = motionTiles.Load(int3(clamp(p + int2(x, y), int2(0, 0), int2(w, h) - 1), 0));
            const float l = dot(v, v);
            if (l > bestLen) {
                bestLen = l;
                best = v;
            }
        }
    }
    return best;
}
// 手前か (a が b より手前: 1、奥: 0。目からの距離のやわらかい比べ)。
float InFront(float a, float b) { return saturate(1 - (a - b) / (0.02 * b + 0.05)); }
// ブレの重み: 動きの長さ `len` の物が、距離 `d` の所まで届くか。
float Cone(float d, float len) { return saturate(1 - d / max(len, 1e-3)); }
float Cylinder(float d, float len) { return 1 - smoothstep(0.95 * len, 1.05 * len, d); }
// 点 p の動きのブレの色 (source: 1 サンプルの HDR)。`amount`: 元の色と混ぜる割合 (0: ブレない)。
float3 MotionBlurAt(int2 p, out float amount) {
    amount = 0;
    const float2 most = motionTiles.Load(int3(p / kMotionTile, 0));
    const float mostLen = length(most);
    if (mostLen < 0.5) return 0;
    amount = smoothstep(0.5, 1.5, mostLen);
    const float2 vc = BlurVelocity(p);
    const float lc = max(length(vc), 0.5);
    const float zc = DistanceAt(p);
    float3 sum = max(source.Load(int3(p, 0)).rgb, 0) / lc;
    float total = 1 / lc;
    const float noise = frac(52.9829189 * frac(dot(float2(p), float2(0.06711056, 0.00583715)))) - 0.5;  // (帯を消すずらし)
    [unroll] for (int k = 0; k < 10; ++k) {
        const float t = lerp(-1, 1, (k + 0.5 + noise) / 10);
        const int2 q = clamp(int2(floor(p + 0.5 + most * t)), int2(0, 0), int2(postDof2.zw) - 1);
        const float d = mostLen * abs(t);
        const float ls = length(BlurVelocity(q));
        const float zs = DistanceAt(q);
        const float w = InFront(zs, zc) * Cone(d, ls) + InFront(zc, zs) * Cone(d, lc) + Cylinder(d, ls) * Cylinder(d, lc) * 2;
        sum += max(source.Load(int3(q, 0)).rgb, 0) * w;
        total += w;
    }
    return sum / total;
}
)";

struct PostConstants {
    float tone[4];
    float autoA[4];
    float autoB[4];
    float bloom[4];
    float bloom2[4];
    float grade[4];
    float grade2[4];
    float vignette[4];
    float lut[4];
    float lut2[4];
    float fxaa[4];
    float dof[4];
    float dof2[4];
    float invProj[16];
    float motion[4];
    float invViewProj[16];
    float prevViewProj[16];
    float nowViewProj[16];
    float taa[4];
    float motion2[4];
};
struct BloomStepConstants {
    float step[4];
};
static_assert(sizeof(PostConstants) % 16 == 0);

// カメラの数 (速度の絵・動きのブレ・被写界深度が使う): 絵の大きさ、揺らした射影の逆行列、今と前のカメラ (揺らしなし)。
// 前のカメラが無い (最初のフレーム): 今のもの (カメラは動いていない)。
void FillCamera(PostConstants& k, const PostEffects::Input& in, const Mat4* previous) {
    k.dof2[2] = static_cast<float>(in.width);
    k.dof2[3] = static_cast<float>(in.height);
    if (const auto inverse = Inverse(in.projection)) std::memcpy(k.invProj, &inverse->m[0][0], sizeof(k.invProj));
    if (const auto inverse = Inverse(in.projection * in.view)) std::memcpy(k.invViewProj, &inverse->m[0][0], sizeof(k.invViewProj));
    const Mat4 now = in.cleanProjection * in.view;
    std::memcpy(k.nowViewProj, &now.m[0][0], sizeof(k.nowViewProj));
    std::memcpy(k.prevViewProj, previous ? &previous->m[0][0] : &now.m[0][0], sizeof(k.prevViewProj));
}

constexpr uint32_t kLumSize = 128;
constexpr uint32_t kLumLevels = 8;  // 128 .. 1

}  // namespace

std::string PostShaderText(unsigned samples) {
    return std::format("#define SAMPLES {}\n", samples > 1 ? samples : 1) + kColorHlsl + kPostHlsl + kPostHlsl2 + kPostHlsl3 + kPostHlsl4;
}

struct PostEffects::Programs {
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> finish, lum, adapt, bloomDown, bloomUp, fxaa, dofDown, dofBlur, cameraVelocity, taa, motionTile, motionNeighbor;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants, bloomStep;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler;
    Microsoft::WRL::ComPtr<ID3D11BlendState> mix;  // 書く値 x 割合 + 今ある値 x (1 - 割合) (割合はブレンドの係数)
};

namespace {

bool CompileOne(ID3D11Device* device, const std::string& text, const char* entry, const char* target, Microsoft::WRL::ComPtr<ID3DBlob>& out,
                std::string* error) {
    Microsoft::WRL::ComPtr<ID3DBlob> messages;
    const HRESULT hr = D3DCompile(text.data(), text.size(), "post", nullptr, nullptr, entry, target,
                                  D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &messages);
    if (FAILED(hr)) {
        if (error) {
            *error = std::format("仕上げのシェーダー {} をコンパイルできませんでした (0x{:08X})", entry, static_cast<uint32_t>(hr));
            if (messages) *error += std::string(": ") + static_cast<const char*>(messages->GetBufferPointer());
        }
        return false;
    }
    (void)device;
    return true;
}

// デバイスとサンプル数ごとのシェーダー (使われている間だけ生きる)。
std::shared_ptr<PostEffects::Programs> ProgramsFor(ID3D11Device* device, unsigned samples, std::string* error) {
    static std::mutex mutex;
    static std::map<std::pair<ID3D11Device*, unsigned>, std::weak_ptr<PostEffects::Programs>> made;
    std::lock_guard lock(mutex);
    std::erase_if(made, [](const auto& kv) { return kv.second.expired(); });
    if (auto found = made[{device, samples}].lock()) return found;
    auto p = std::make_shared<PostEffects::Programs>();
    const std::string text = PostShaderText(samples);
    Microsoft::WRL::ComPtr<ID3DBlob> code;
    if (!CompileOne(device, text, "FullVS", "vs_4_0", code, error) ||
        FAILED(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &p->vs))) {
        return nullptr;
    }
    const std::pair<const char*, Microsoft::WRL::ComPtr<ID3D11PixelShader>*> pixel[] = {{"FinishPS", &p->finish}, {"LumPS", &p->lum}, {"AdaptPS", &p->adapt},
                                                                                     {"BloomDownPS", &p->bloomDown}, {"BloomUpPS", &p->bloomUp},
                                                                                     {"FxaaPS", &p->fxaa}, {"DofDownPS", &p->dofDown}, {"DofBlurPS", &p->dofBlur},
                                                                                     {"CameraVelocityPS", &p->cameraVelocity}, {"TaaPS", &p->taa}, {"MotionTilePS", &p->motionTile}, {"MotionNeighborPS", &p->motionNeighbor}};
    for (const auto& [entry, ps] : pixel) {
        if (!CompileOne(device, text, entry, "ps_4_0", code, error) ||
            FAILED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, ps->GetAddressOf()))) {
            return nullptr;
        }
    }
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(PostConstants);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_BUFFER_DESC sb = bd;
    sb.ByteWidth = sizeof(BloomStepConstants);
    D3D11_BLEND_DESC mix{};
    mix.RenderTarget[0].BlendEnable = TRUE;
    mix.RenderTarget[0].SrcBlend = D3D11_BLEND_BLEND_FACTOR;
    mix.RenderTarget[0].DestBlend = D3D11_BLEND_INV_BLEND_FACTOR;
    mix.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    mix.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    mix.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    mix.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    mix.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device->CreateBuffer(&bd, nullptr, &p->constants)) || FAILED(device->CreateBuffer(&sb, nullptr, &p->bloomStep)) ||
        FAILED(device->CreateSamplerState(&sd, &p->sampler)) || FAILED(device->CreateBlendState(&mix, &p->mix))) {
        if (error) *error = "仕上げの定数バッファーを作れませんでした";
        return nullptr;
    }
    made[{device, samples}] = p;
    return p;
}

}  // namespace

bool PostEffects::Ensure(ID3D11Device* device, const Input& in, std::string* error) {
    if (device != device_) {
        *this = PostEffects{};
        device_ = device;
    }
    if (!programs_ || programsSamples_ != in.samples) {
        programs_ = ProgramsFor(device, in.samples, error);
        if (!programs_) return false;
        programsSamples_ = in.samples;
    }
    if (in.settings && in.settings->fxaa && (!ldr_ || ldrWidth_ != in.width || ldrHeight_ != in.height)) {
        ldr_.Reset();
        ldrTarget_.Reset();
        ldrView_.Reset();
        ldrWidth_ = ldrHeight_ = 0;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = in.width;
        td.Height = in.height;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&td, nullptr, &ldr_)) || FAILED(device->CreateRenderTargetView(ldr_.Get(), nullptr, &ldrTarget_)) ||
            FAILED(device->CreateShaderResourceView(ldr_.Get(), nullptr, &ldrView_))) {
            ldr_.Reset();
            if (error) *error = "FXAA の絵を作れませんでした";
            return false;
        }
        ldrWidth_ = in.width;
        ldrHeight_ = in.height;
    }
    if (in.settings && in.settings->taa && in.samples <= 1 && (!taa_[0] || taaWidth_ != in.width || taaHeight_ != in.height)) {
        taaWidth_ = taaHeight_ = 0;
        taaHistory_ = false;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = in.width;
        td.Height = in.height;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        for (int k = 0; k < 2; ++k) {
            taa_[k].Reset();
            taaTarget_[k].Reset();
            taaView_[k].Reset();
            if (FAILED(device->CreateTexture2D(&td, nullptr, &taa_[k])) || FAILED(device->CreateRenderTargetView(taa_[k].Get(), nullptr, &taaTarget_[k])) ||
                FAILED(device->CreateShaderResourceView(taa_[k].Get(), nullptr, &taaView_[k]))) {
                taa_[0].Reset();
                if (error) *error = "TAA の絵を作れませんでした";
                return false;
            }
        }
        taaWidth_ = in.width;
        taaHeight_ = in.height;
    }
    const uint32_t tilesW = MotionTiles(in.width), tilesH = MotionTiles(in.height);
    if (in.settings && in.settings->motionBlur && in.depthView && (!motionTiles_[0] || motionTilesWidth_ != tilesW || motionTilesHeight_ != tilesH)) {
        motionTilesWidth_ = motionTilesHeight_ = 0;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = tilesW;
        td.Height = tilesH;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R16G16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        for (int k = 0; k < 2; ++k) {
            motionTiles_[k].Reset();
            motionTilesTarget_[k].Reset();
            motionTilesView_[k].Reset();
            if (FAILED(device->CreateTexture2D(&td, nullptr, &motionTiles_[k])) ||
                FAILED(device->CreateRenderTargetView(motionTiles_[k].Get(), nullptr, &motionTilesTarget_[k])) ||
                FAILED(device->CreateShaderResourceView(motionTiles_[k].Get(), nullptr, &motionTilesView_[k]))) {
                motionTiles_[0].Reset();
                if (error) *error = "動きのブレの絵を作れませんでした";
                return false;
            }
        }
        motionTilesWidth_ = tilesW;
        motionTilesHeight_ = tilesH;
    }
    const bool wantAuto = in.settings && in.settings->autoExposure;
    const uint32_t levels = in.settings && in.settings->bloom ? BloomLevels(in.width, in.height) : 0;
    const bool wantDof = in.settings && in.settings->dof && in.depthView;
    if (wantDof && (!dof_[0] || dofWidth_ != in.width || dofHeight_ != in.height)) {
        dofWidth_ = dofHeight_ = 0;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = std::max(1u, (in.width + 1) / 2);
        td.Height = std::max(1u, (in.height + 1) / 2);
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        for (int k = 0; k < 2; ++k) {
            dof_[k].Reset();
            dofTarget_[k].Reset();
            dofView_[k].Reset();
            if (FAILED(device->CreateTexture2D(&td, nullptr, &dof_[k])) || FAILED(device->CreateRenderTargetView(dof_[k].Get(), nullptr, &dofTarget_[k])) ||
                FAILED(device->CreateShaderResourceView(dof_[k].Get(), nullptr, &dofView_[k]))) {
                dof_[0].Reset();
                if (error) *error = "被写界深度の絵を作れませんでした";
                return false;
            }
        }
        dofWidth_ = in.width;
        dofHeight_ = in.height;
    }
    const bool wantMotion = in.settings && in.settings->motionBlur && in.depthView;
    if (!wantAuto && levels == 0 && !wantDof && !wantMotion) return true;
    if (in.samples > 1 && (!resolved_ || width_ != in.width || height_ != in.height)) {
        resolved_.Reset();
        resolvedView_.Reset();
        D3D11_TEXTURE2D_DESC td{};
        td.Width = in.width;
        td.Height = in.height;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&td, nullptr, &resolved_)) || FAILED(device->CreateShaderResourceView(resolved_.Get(), nullptr, &resolvedView_))) {
            resolved_.Reset();
            if (error) *error = "仕上げの絵 (1 サンプルの HDR) を作れませんでした";
            return false;
        }
        width_ = in.width;
        height_ = in.height;
    }
    if (levels > 0 && (bloomLevels_ != levels || bloomWidth_ != in.width || bloomHeight_ != in.height)) {
        bloomLevels_ = 0;
        for (uint32_t k = 0; k < kBloomLevels; ++k) {
            bloom_[k].Reset();
            bloomTarget_[k].Reset();
            bloomView_[k].Reset();
        }
        D3D11_TEXTURE2D_DESC td{};
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R11G11B10_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        for (uint32_t k = 0; k < levels; ++k) {
            td.Width = BloomSize(in.width, k);
            td.Height = BloomSize(in.height, k);
            if (FAILED(device->CreateTexture2D(&td, nullptr, &bloom_[k])) || FAILED(device->CreateRenderTargetView(bloom_[k].Get(), nullptr, &bloomTarget_[k])) ||
                FAILED(device->CreateShaderResourceView(bloom_[k].Get(), nullptr, &bloomView_[k]))) {
                if (error) *error = "ブルームの絵を作れませんでした";
                return false;
            }
        }
        bloomLevels_ = levels;
        bloomWidth_ = in.width;
        bloomHeight_ = in.height;
    }
    if (!wantAuto) return true;
    if (!lum_) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = kLumSize;
        td.MipLevels = kLumLevels;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R16_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        bool ok = SUCCEEDED(device->CreateTexture2D(&td, nullptr, &lum_)) && SUCCEEDED(device->CreateRenderTargetView(lum_.Get(), nullptr, &lumTarget_)) &&
                  SUCCEEDED(device->CreateShaderResourceView(lum_.Get(), nullptr, &lumView_));
        td.Width = td.Height = 1;
        td.MipLevels = 1;
        td.Format = DXGI_FORMAT_R32_FLOAT;
        td.MiscFlags = 0;
        for (int k = 0; k < 2 && ok; ++k) {
            ok = SUCCEEDED(device->CreateTexture2D(&td, nullptr, &ev_[k])) && SUCCEEDED(device->CreateRenderTargetView(ev_[k].Get(), nullptr, &evTarget_[k])) &&
                 SUCCEEDED(device->CreateShaderResourceView(ev_[k].Get(), nullptr, &evView_[k]));
        }
        if (!ok) {
            lum_.Reset();
            if (error) *error = "自動露出の絵を作れませんでした";
            return false;
        }
        history_ = false;
    }
    return true;
}

ID3D11RenderTargetView* PostEffects::BeginVelocity(ID3D11Device* device, ID3D11DeviceContext* ctx, const Input& in, std::string* error) {
    velocityNow_ = false;
    if (!device || !ctx || !in.depthView || in.width == 0 || in.height == 0) {
        if (error) *error = "場面の深度を読めません";
        return nullptr;
    }
    if (!Ensure(device, in, error)) return nullptr;
    if (!velocity_ || velocityWidth_ != in.width || velocityHeight_ != in.height || velocitySamples_ != in.samples) {
        velocity_.Reset();
        velocityTarget_.Reset();
        velocityView_.Reset();
        velocityWidth_ = velocityHeight_ = 0;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = in.width;
        td.Height = in.height;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R16G16_FLOAT;
        td.SampleDesc.Count = std::max(1u, in.samples);
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&td, nullptr, &velocity_)) || FAILED(device->CreateRenderTargetView(velocity_.Get(), nullptr, &velocityTarget_)) ||
            FAILED(device->CreateShaderResourceView(velocity_.Get(), nullptr, &velocityView_))) {
            velocity_.Reset();
            if (error) *error = "速度の絵を作れませんでした";
            return nullptr;
        }
        velocityWidth_ = in.width;
        velocityHeight_ = in.height;
        velocitySamples_ = in.samples;
    }
    Programs& p = *programs_;
    PostConstants k{};
    FillCamera(k, in, PreviousViewProj());
    ctx->UpdateSubresource(p.constants.Get(), 0, nullptr, &k, 0, 0);
    ID3D11Buffer* cb = p.constants.Get();
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(p.vs.Get(), nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, &cb);
    ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    ctx->OMSetDepthStencilState(nullptr, 0);
    ctx->RSSetState(nullptr);
    ID3D11RenderTargetView* target = velocityTarget_.Get();
    ctx->OMSetRenderTargets(1, &target, nullptr);
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(in.width), static_cast<float>(in.height), 0, 1};
    ctx->RSSetViewports(1, &vp);
    ctx->PSSetShaderResources(8, 1, &in.depthView);
    ctx->PSSetShader(p.cameraVelocity.Get(), nullptr, 0);
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(8, 1, &none);
    velocityNow_ = true;
    return target;
}

bool PostEffects::Run(ID3D11Device* device, ID3D11DeviceContext* ctx, const Input& in, std::string* error) {
    if (!device || !ctx || !in.hdr || !in.hdrView || !in.target || in.width == 0 || in.height == 0) return false;
    if (!Ensure(device, in, error)) return false;
    const PostSettings none{.tone = ToneCurve::None};
    const PostSettings& s = in.settings ? *in.settings : none;
    const bool autoExposure = in.settings && s.autoExposure && lum_;
    const uint32_t levels = in.settings && s.bloom && s.bloomIntensity > 0 && bloomLevels_ == BloomLevels(in.width, in.height) ? bloomLevels_ : 0;
    Programs& p = *programs_;

    PostConstants k{};
    k.tone[0] = static_cast<float>(s.tone);
    k.tone[1] = std::exp2(std::isfinite(s.exposure) ? s.exposure : 0.f);
    k.tone[2] = autoExposure ? 1.f : 0.f;
    k.autoA[0] = in.dt;
    k.autoA[1] = std::min(s.autoMin, s.autoMax);
    k.autoA[2] = std::max(s.autoMin, s.autoMax);
    k.autoA[3] = history_ ? 0.f : 1.f;
    k.autoB[0] = s.darkSpeed;
    k.autoB[1] = s.brightSpeed;
    k.autoB[2] = static_cast<float>(kLumLevels - 1);
    k.autoB[3] = 1.f / kLumSize;
    if (levels > 0) {
        const float strength = std::max(s.bloomIntensity, 0.f);
        k.bloom[0] = std::max(s.bloomTint.x, 0.f) * strength;
        k.bloom[1] = std::max(s.bloomTint.y, 0.f) * strength;
        k.bloom[2] = std::max(s.bloomTint.z, 0.f) * strength;
    }
    k.bloom[3] = s.bloomThreshold;
    k.bloom2[0] = s.bloomKnee;
    auto finite = [](float v, float otherwise) { return std::isfinite(v) ? v : otherwise; };
    k.grade[0] = std::max(finite(s.colorScale.x, 1), 0.f);
    k.grade[1] = std::max(finite(s.colorScale.y, 1), 0.f);
    k.grade[2] = std::max(finite(s.colorScale.z, 1), 0.f);
    k.grade[3] = std::max(finite(s.contrast, 1), 0.f);
    k.grade2[0] = std::max(finite(s.saturation, 1), 0.f);
    k.grade2[1] = std::clamp(finite(s.vignette, 0), 0.f, 1.f);
    k.grade2[2] = VignettePower(s.vignetteSoftness);
    k.grade2[3] = static_cast<float>(in.width) / static_cast<float>(in.height);
    k.vignette[0] = std::max(finite(s.vignetteColor.x, 0), 0.f);
    k.vignette[1] = std::max(finite(s.vignetteColor.y, 0), 0.f);
    k.vignette[2] = std::max(finite(s.vignetteColor.z, 0), 0.f);
    // 色の表: 変わったときだけ GPU へ (3D の絵。R32G32B32A32_FLOAT)。
    if (s.lut != lut_) {
        lut_ = s.lut;
        lutView_.Reset();
        if (lut_ && lut_->size >= 2 && lut_->data.size() == static_cast<size_t>(lut_->size) * lut_->size * lut_->size) {
            std::vector<float> texels(lut_->data.size() * 4);
            for (size_t t = 0; t < lut_->data.size(); ++t) {
                texels[t * 4 + 0] = lut_->data[t].x;
                texels[t * 4 + 1] = lut_->data[t].y;
                texels[t * 4 + 2] = lut_->data[t].z;
                texels[t * 4 + 3] = 1.f;
            }
            D3D11_TEXTURE3D_DESC td{};
            td.Width = td.Height = td.Depth = lut_->size;
            td.MipLevels = 1;
            td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
            td.Usage = D3D11_USAGE_IMMUTABLE;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            const D3D11_SUBRESOURCE_DATA init{texels.data(), lut_->size * 16u, lut_->size * lut_->size * 16u};
            Ptr<ID3D11Texture3D> tex;
            if (FAILED(device->CreateTexture3D(&td, &init, &tex)) || FAILED(device->CreateShaderResourceView(tex.Get(), nullptr, &lutView_))) {
                lutView_.Reset();
                log::Warn("色の表 (LUT) を GPU に置けませんでした ({} x {} x {})", lut_->size, lut_->size, lut_->size);
            }
        }
    }
    k.fxaa[0] = 1.f / static_cast<float>(in.width);
    k.fxaa[1] = 1.f / static_cast<float>(in.height);
    const bool dof = in.settings && s.dof && in.depthView && dof_[0] && dofWidth_ == in.width && dofHeight_ == in.height;
    const float dofRadius = DofRadius(in.height, s.dofStrength);
    if (dof) {
        k.dof[0] = 1;
        k.dof[1] = std::max(std::isfinite(s.dofFocus) ? s.dofFocus : 10.f, 0.f);
        k.dof[2] = std::max(std::isfinite(s.dofRange) ? s.dofRange : 3.f, 0.f);
        k.dof[3] = s.dofNear ? 1.f : 0.f;
        k.dof2[0] = dofRadius * 0.5f;
        k.dof2[1] = dofRadius;
    }
    FillCamera(k, in, PreviousViewProj());
    // 動きのブレ: 前のフレームのカメラと、このフレームの速度の絵があるときだけ (無い・時間が進まない: ブレない)。
    const float motionScale = MotionScale(s.motionStrength, in.dt);
    const bool motion = in.settings && s.motionBlur && in.depthView && hasPrevious_ && motionScale > 0 && velocityNow_ && motionTiles_[0] &&
                        motionTilesWidth_ == MotionTiles(in.width) && motionTilesHeight_ == MotionTiles(in.height);
    if (motion) {
        k.motion[0] = 1;
        k.motion[1] = motionScale;
        k.motion[2] = MotionLimit(in.height, s.motionMax);
        k.motion2[0] = s.motionCamera ? 1.f : 0.f;
    }
    // 速度の絵 (BeginVelocity がこのフレームに書いたもの)。
    ID3D11ShaderResourceView* velocity = velocityNow_ ? velocityView_.Get() : nullptr;
    velocityNow_ = false;
    if (velocity && in.settings && s.showVelocity) k.taa[3] = 1;
    // TAA: 1 サンプルの絵で、速度の絵があるときだけ (無いフレームは前の絵を捨てる: 次に使うときは今の絵から始める)。
    const bool taa = in.settings && s.taa && in.samples <= 1 && velocity && in.depthView && taa_[0] && taaWidth_ == in.width && taaHeight_ == in.height;
    if (taa) {
        k.taa[0] = 1;
        k.taa[1] = std::clamp(finite(s.taaSharpness, 0), 0.f, 1.f);
        k.taa[2] = taaHistory_ ? 1.f : 0.f;
    } else {
        taaHistory_ = false;
    }
    // 次のフレームの「前のカメラ」(揺らしなし)。
    previousViewProj_ = in.cleanProjection * in.view;
    hasPrevious_ = true;
    if (lutView_ && in.settings) {
        k.vignette[3] = std::clamp(finite(s.lutAmount, 1), 0.f, 1.f);
        k.lut[0] = lut_->domainMin.x;
        k.lut[1] = lut_->domainMin.y;
        k.lut[2] = lut_->domainMin.z;
        k.lut[3] = static_cast<float>(lut_->size);
        k.lut2[0] = 1.f / (lut_->domainMax.x - lut_->domainMin.x);
        k.lut2[1] = 1.f / (lut_->domainMax.y - lut_->domainMin.y);
        k.lut2[2] = 1.f / (lut_->domainMax.z - lut_->domainMin.z);
    }
    ctx->UpdateSubresource(p.constants.Get(), 0, nullptr, &k, 0, 0);

    ID3D11Buffer* cb = p.constants.Get();
    ID3D11SamplerState* sampler = p.sampler.Get();
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(p.vs.Get(), nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, &cb);
    ctx->PSSetSamplers(0, 1, &sampler);
    ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    ctx->OMSetDepthStencilState(nullptr, 0);
    ctx->RSSetState(nullptr);
    ID3D11ShaderResourceView* noViews[13] = {};

    // TAA: 今の絵と前の TAA の絵を混ぜて、もう一方の絵へ。この後の仕上げは全部この絵を読む (揺れの無い絵)。
    ID3D11ShaderResourceView* hdrView = in.hdrView;
    if (taa) {
        const int next = 1 - taaNow_;
        ID3D11RenderTargetView* t = taaTarget_[next].Get();
        ctx->OMSetRenderTargets(1, &t, nullptr);
        const D3D11_VIEWPORT tv{0, 0, static_cast<float>(in.width), static_cast<float>(in.height), 0, 1};
        ctx->RSSetViewports(1, &tv);
        ID3D11ShaderResourceView* views[12] = {in.hdrView, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, in.depthView, nullptr, velocity,
                                               taaView_[taaNow_].Get()};
        ctx->PSSetShaderResources(0, 12, views);
        ctx->PSSetShader(p.taa.Get(), nullptr, 0);
        ctx->Draw(3, 0);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->PSSetShaderResources(0, 12, noViews);
        taaNow_ = next;
        taaHistory_ = true;
        hdrView = taaView_[next].Get();
    }

    // 自動露出とブルームが読む、1 サンプルの HDR。
    ID3D11ShaderResourceView* src = hdrView;
    if ((autoExposure || levels > 0 || dof || k.motion[0] > 0) && in.samples > 1) {
        ctx->ResolveSubresource(resolved_.Get(), 0, in.hdr, 0, DXGI_FORMAT_R16G16B16A16_FLOAT);
        src = resolvedView_.Get();
    }

    // 自動露出: log の明るさ -> 平均 -> 前の EV から近づける。
    if (autoExposure) {
        ID3D11RenderTargetView* lumTarget = lumTarget_.Get();
        ctx->OMSetRenderTargets(1, &lumTarget, nullptr);
        const D3D11_VIEWPORT lv{0, 0, static_cast<float>(kLumSize), static_cast<float>(kLumSize), 0, 1};
        ctx->RSSetViewports(1, &lv);
        ctx->PSSetShaderResources(2, 1, &src);
        ctx->PSSetShader(p.lum.Get(), nullptr, 0);
        ctx->Draw(3, 0);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->PSSetShaderResources(2, 1, noViews);
        ctx->GenerateMips(lumView_.Get());

        const int next = 1 - evNow_;
        ID3D11RenderTargetView* evTarget = evTarget_[next].Get();
        ctx->OMSetRenderTargets(1, &evTarget, nullptr);
        const D3D11_VIEWPORT ev{0, 0, 1, 1, 0, 1};
        ctx->RSSetViewports(1, &ev);
        ID3D11ShaderResourceView* lumView = lumView_.Get();
        ID3D11ShaderResourceView* before = evView_[evNow_].Get();
        ctx->PSSetShaderResources(3, 1, &lumView);
        ctx->PSSetShaderResources(4, 1, &before);
        ctx->PSSetShader(p.adapt.Get(), nullptr, 0);
        ctx->Draw(3, 0);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->PSSetShaderResources(3, 2, noViews);
        evNow_ = next;
        history_ = true;
    } else {
        history_ = false;  // (次に自動露出をオンにしたら、すぐ合わせる)
    }

    // ブルーム: 縮めて (最初の段で露出としきい値)、戻りながら広げて混ぜる。
    ID3D11ShaderResourceView* evView = autoExposure ? evView_[evNow_].Get() : nullptr;
    if (levels > 0) {
        ID3D11Buffer* stepCb = p.bloomStep.Get();
        ctx->PSSetConstantBuffers(1, 1, &stepCb);
        ctx->PSSetShaderResources(1, 1, &evView);
        auto step = [&](uint32_t into, ID3D11ShaderResourceView* from, uint32_t fromW, uint32_t fromH, bool first) {
            const BloomStepConstants b{{1.f / static_cast<float>(fromW), 1.f / static_cast<float>(fromH), first ? 1.f : 0.f, 0.f}};
            ctx->UpdateSubresource(p.bloomStep.Get(), 0, nullptr, &b, 0, 0);
            ID3D11RenderTargetView* t = bloomTarget_[into].Get();
            ctx->OMSetRenderTargets(1, &t, nullptr);
            const D3D11_VIEWPORT bv{0, 0, static_cast<float>(BloomSize(in.width, into)), static_cast<float>(BloomSize(in.height, into)), 0, 1};
            ctx->RSSetViewports(1, &bv);
            ctx->PSSetShaderResources(6, 1, &from);
            ctx->Draw(3, 0);
            ctx->OMSetRenderTargets(0, nullptr, nullptr);
            ctx->PSSetShaderResources(6, 1, noViews);
        };
        ctx->PSSetShader(p.bloomDown.Get(), nullptr, 0);
        for (uint32_t l = 0; l < levels; ++l) {
            if (l == 0) {
                step(0, src, in.width, in.height, true);
            } else {
                step(l, bloomView_[l - 1].Get(), BloomSize(in.width, l - 1), BloomSize(in.height, l - 1), false);
            }
        }
        ctx->PSSetShader(p.bloomUp.Get(), nullptr, 0);
        const float mixUp = BloomMix(s.bloomScatter);
        const float factor[4] = {mixUp, mixUp, mixUp, mixUp};
        ctx->OMSetBlendState(p.mix.Get(), factor, 0xFFFFFFFF);
        for (uint32_t l = levels - 1; l-- > 0;) step(l, bloomView_[l + 1].Get(), BloomSize(in.width, l + 1), BloomSize(in.height, l + 1), false);
        ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    }

    // 被写界深度: 縮めて (ぼけの割合を a に)、円の中を集めてぼかす。
    if (dof) {
        const D3D11_VIEWPORT hv{0, 0, static_cast<float>(std::max(1u, (in.width + 1) / 2)), static_cast<float>(std::max(1u, (in.height + 1) / 2)), 0, 1};
        ctx->RSSetViewports(1, &hv);
        ID3D11RenderTargetView* t0 = dofTarget_[0].Get();
        ctx->OMSetRenderTargets(1, &t0, nullptr);
        ctx->PSSetShaderResources(2, 1, &src);
        ctx->PSSetShaderResources(8, 1, &in.depthView);
        ctx->PSSetShader(p.dofDown.Get(), nullptr, 0);
        ctx->Draw(3, 0);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->PSSetShaderResources(2, 1, noViews);
        ID3D11RenderTargetView* t1 = dofTarget_[1].Get();
        ctx->OMSetRenderTargets(1, &t1, nullptr);
        ID3D11ShaderResourceView* down = dofView_[0].Get();
        ctx->PSSetShaderResources(6, 1, &down);
        ctx->PSSetShader(p.dofBlur.Get(), nullptr, 0);
        ctx->Draw(3, 0);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->PSSetShaderResources(6, 1, noViews);
    }

    // 動きのブレの四角: 四角ごとの一番長い動き -> まわり 3 x 3 の一番長い動き (仕上げが読む)。
    if (motion) {
        const D3D11_VIEWPORT mv{0, 0, static_cast<float>(motionTilesWidth_), static_cast<float>(motionTilesHeight_), 0, 1};
        ctx->RSSetViewports(1, &mv);
        ID3D11RenderTargetView* t0 = motionTilesTarget_[0].Get();
        ctx->OMSetRenderTargets(1, &t0, nullptr);
        ctx->PSSetShaderResources(8, 1, &in.depthView);
        ctx->PSSetShaderResources(10, 1, &velocity);
        ctx->PSSetShader(p.motionTile.Get(), nullptr, 0);
        ctx->Draw(3, 0);
        ID3D11RenderTargetView* t1 = motionTilesTarget_[1].Get();
        ctx->OMSetRenderTargets(1, &t1, nullptr);
        ID3D11ShaderResourceView* tiles = motionTilesView_[0].Get();
        ctx->PSSetShaderResources(12, 1, &tiles);
        ctx->PSSetShader(p.motionNeighbor.Get(), nullptr, 0);
        ctx->Draw(3, 0);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->PSSetShaderResources(0, 13, noViews);
    }

    // 仕上げ: 8 ビットの描き先へ (FXAA のときは、まず 1 サンプルの絵へ)。
    const bool fxaa = in.settings && s.fxaa && ldrView_ && ldrWidth_ == in.width && ldrHeight_ == in.height;
    ID3D11RenderTargetView* finishTarget = fxaa ? ldrTarget_.Get() : in.target;
    ctx->OMSetRenderTargets(1, &finishTarget, nullptr);
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(in.width), static_cast<float>(in.height), 0, 1};
    ctx->RSSetViewports(1, &vp);
    const bool depthUsed = dof || k.motion[0] > 0;
    ID3D11ShaderResourceView* views[13] = {hdrView, evView, k.motion[0] > 0 ? src : nullptr, nullptr, nullptr, levels > 0 ? bloomView_[0].Get() : nullptr, nullptr,
                                           lutView_.Get(), depthUsed ? in.depthView : nullptr, dof ? dofView_[1].Get() : nullptr, velocity,
                                           nullptr, motion ? motionTilesView_[1].Get() : nullptr};
    ctx->PSSetShaderResources(0, 13, views);
    ctx->PSSetShader(p.finish.Get(), nullptr, 0);
    ctx->Draw(3, 0);
    ctx->PSSetShaderResources(0, 13, noViews);
    if (fxaa) {
        ctx->OMSetRenderTargets(1, &in.target, nullptr);
        ID3D11ShaderResourceView* ldr = ldrView_.Get();
        ctx->PSSetShaderResources(2, 1, &ldr);
        ctx->PSSetShader(p.fxaa.Get(), nullptr, 0);
        ctx->Draw(3, 0);
        ctx->PSSetShaderResources(2, 1, noViews);
    }
    return true;
}

}  // namespace rm::space3d
