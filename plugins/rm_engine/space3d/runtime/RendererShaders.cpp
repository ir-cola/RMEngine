// レンダラーのシェーダー (HLSL のテキスト): RendererShaders.h を見ること。

#include "rm_engine/space3d/runtime/RendererShaders.h"

#include "rm_engine/space3d/runtime/Reflections.h"
#include "rm_engine/space3d/runtime/Renderer3D.h"
#include "rm_engine/space3d/runtime/SkyShader.h"
#include "rm_engine/space3d/runtime/Toon.h"
#include "rm_engine/space3d/runtime/Velocity.h"

#include <format>

namespace rm::space3d {

namespace {

// 行列は列ごとに (m[column][row]) 並べて持つ。これは HLSL の標準の詰め方なので、そのまま
// GPU に渡せて、mul(matrix, vector) は matrix * vector の意味になる。
// (それぞれ別のリテラルにする: 1 つは最大 16 KB まで)
constexpr char kShadersFirst[] = R"(
cbuffer Frame : register(b0) {
    float4x4 viewProj;
    float4x4 lightViewProj;  // ShadowVS: ワールド -> 描いている途中のシャドウマップ (x, y -1..1、深度 0..1)
    float4 eye;              // xyz: カメラの位置 (ワールド)
    float4 fog;              // rgb: 色 (線形)、a: 濃さ (1 m あたり。0: 無し) - RenderFrame::fog
    float4 aoInfo;           // x: 1 = AO の絵 (t9) を環境光に掛ける、yz: AO の絵の大きさ (場面の半分。AmbientOcclusion.h)
    float4 screenSize;       // xy: 描く絵の大きさ (ピクセル。輪郭線の太さ)
};
// 霧 (RenderFrame::fog): 遠いほどその色 (線形) が増える。
float3 Fogged(float3 c, float3 wpos) {
    if (fog.a <= 0) return c;
    return lerp(fog.rgb, c, exp(-fog.a * distance(wpos, eye.xyz)));
}
// フレームの全部の物と材質の数値。1 フレームに 1 回書く (Renderer3D.cpp の things_)。
// 描画は、その物と材質がどこにあるかを持つ (DRAW: x, y。float4 単位。z は骨の行列 - 下の bones):
//   物:   world (4 列)、normalWorld (3 列: world の逆行列の転置 - 法線が直角のまま保たれる)、
//         color (画面の色)、highlight (縁の光: rgb、a = 強さ)
//   材質: material (その色。線形: `color` を掛ける)、paint (x: 1 = 色の絵あり、y: アルファ
//         0 不透明 / 1 マスク / 2 ブレンド、z: マスクのしきい値、w: 1 = 法線マップあり)、
//         pbr (x: 金属度、y: 粗さ、z: 法線マップの強さ、w: 1 = 金属 / 粗さの絵あり)、
//         emissive (rgb: 出す光。線形、w: 1 = 発光の絵あり)、
//         uvMove (xy: 絵の繰り返し、zw: 絵のずらし - 絵の uv = 頂点の uv * xy + zw。ここまでが面の数 kSurfaceFloat4s)、
//         続いてアニメ塗りの数 (LoadToon: Toon.h の PackToon。材質の数は全部で kMaterialFloat4s)
Buffer<float4> things : register(t6);
static float4x4 world;
static float3x3 normalWorld;
static float4 color, highlight, material, paint, pbr, emissive, uvMove;
void LoadPlace(uint at) {
    world = transpose(float4x4(things.Load(at), things.Load(at + 1), things.Load(at + 2), things.Load(at + 3)));
    normalWorld = transpose(float3x3(things.Load(at + 4).xyz, things.Load(at + 5).xyz, things.Load(at + 6).xyz));
}
void LoadLook(uint2 draw) {
    color = things.Load(draw.x + 7);
    highlight = things.Load(draw.x + 8);
    material = things.Load(draw.y);
    paint = things.Load(draw.y + 1);
    pbr = things.Load(draw.y + 2);
    emissive = things.Load(draw.y + 3);
    uvMove = things.Load(draw.y + 4);
}
// 自動の LOD の段を混ぜる網目 (docs/LOD.md 2-d。値は MeshLod.h の DitherValue が作る。網目の式はここ 1 か所)。値は物の数値の
// normalWorld の 1 列目の w: 0 網目なし・正 (新しい段) は網目の値 < t の所だけ・負 (前の段) は >= t の所だけ (t = |値| - 1)。
// 2 つの段を合わせると、どのピクセルもちょうど一方が描く。網目は 4 x 4 のバイエル行列 (TAA があるとほとんど見えない)。
static const float kLodBayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
void LodDither(float4 svpos, uint thing) {
    const float v = things.Load(thing + 4).w;
    if (v == 0) return;
    const uint2 p = uint2(svpos.xy) & 3;
    const float d = (kLodBayer[p.y * 4 + p.x] + 0.5) / 16;
    const float t = abs(v) - 1;
    if (v > 0 ? d >= t : d < t) discard;
}
// アニメ塗りの数 (Toon.h の PackToon の並び)。toonShade.w: 0 リアル、1 影の色を自分で選ぶ、2 自動。
static float4 toonShade, toonTint, toonBand, toonRim, toonRimShape, toonLine, toonLineColor;
void LoadToon(uint material) {
    const uint at = material + kSurfaceFloat4s;
    toonShade = things.Load(at);
    toonTint = things.Load(at + 1);
    toonBand = things.Load(at + 2);      // x 境目、y ぼかし、z 1 = 光で明るくしすぎない、w AO の割合
    toonRim = things.Load(at + 3);       // rgb リムの色、w 鋭さ
    toonRimShape = things.Load(at + 4);  // x 広さ、y ぼかし、z ふだんの強さ、w 逆光の強さ
    toonLine = things.Load(at + 5);      // x 1 = 影の側にもリム、y 線 (0 無し・1 画面・2 世界)、z 太さ、w 光で暗くする割合
    toonLineColor = things.Load(at + 6); // rgb 線の色
}
// フレームの光 (Lighting.h の LightBlock: 1 フレームに 1 回入れる)。
cbuffer Lights : register(b1) {
    float4 lightInfo;         // x: 数
    float4 ambientSky;        // rgb: 上を向いた面の環境光
    float4 ambientGround;     // rgb: ... 下を向いた面の
    float4 lightPos[8];       // xyz: 位置 (点光源・スポット)、w: 0 向きのある光、1 点光源、2 スポット
    float4 lightDir[8];       // xyz: 光が進む向き、w: 届く距離
    float4 lightColor[8];     // rgb: 色 x 強さ、w: 1 = その影は太陽のマップ
    float4 lightSpot[8];      // x: 円錐の縁の cos、y: 弱まり始める所の cos
    float4 lightShadow[8];    // 点光源 / スポット: x: 最初のマップ (-1: 無し)、y: 距離あたりの法線のずらし、z: 距離 1 での深度のバイアス
};
// フレームのシャドウマップ (Renderer3D.cpp の ShadowConstants)。
cbuffer Shadows : register(b2) {
    float4x4 sunViewProj[3];    // ワールド -> 太陽のマップ (1 枚、またはカスケード)
    float4x4 localViewProj[8];  // ワールド -> 点光源 / スポットのマップ
    float4 sunInfo[3];          // x: 目の前でマップが終わる所、y: 法線のずらし (ワールド)、z: 深度のバイアス
    float4 shadowInfo;          // x: 太陽のマップの数 (0: 無し)、y: 太陽のマップの 1 テクセル (uv)、z: ... 他のもの
    float4 viewForward;         // xyz: カメラが向く方向
    float4 atlas;               // マップがテクスチャの中で並ぶ様子。xy: 太陽の列、行。zw: 他のものの列、行
};
// シャドウマップは種類ごとに、1 枚のテクスチャの中に並べる (タイル)。(マップの配列だと、
// サンプラーで比較するのに ps_4_1 が要る。)
Texture2D sunMaps : register(t0);
Texture2D localMaps : register(t5);
SamplerComparisonState shadowSampler : register(s0);
Texture2D baseMap : register(t1);        // sRGB: 線形として読む
Texture2D metalRoughMap : register(t2);  // b: 金属、g: 粗さ
Texture2D normalMap : register(t3);      // 接線空間 (x 右、y 上、z 手前)
Texture2D emissionMap : register(t4);    // sRGB
SamplerState baseSampler : register(s1);
Texture2D aoMap : register(t9);          // AO (r: 遮られていない割合。半分の大きさ)

// この点の AO (1: 遮られない)。画面のピクセル (SV_Position) から、半分の大きさの絵を 4 点で線形に読む。
float AmbientOcclusionAt(float4 svpos) {
    if (aoInfo.x < 0.5) return 1;
    float2 f = svpos.xy * 0.5 - 0.5;
    int2 b = (int2)floor(f);
    float2 t = f - b;
    int2 top = int2(aoInfo.yz) - 1;
    float a = aoMap.Load(int3(clamp(b, int2(0, 0), top), 0)).r;
    float c = aoMap.Load(int3(clamp(b + int2(1, 0), int2(0, 0), top), 0)).r;
    float d = aoMap.Load(int3(clamp(b + int2(0, 1), int2(0, 0), top), 0)).r;
    float e = aoMap.Load(int3(clamp(b + int2(1, 1), int2(0, 0), top), 0)).r;
    return saturate(lerp(lerp(a, c, t.x), lerp(d, e, t.x), t.y));
}
// 描いている点の AO (MeshPS・TerrainPS が Shade の前に決める。環境光にだけ掛ける)。
static float aoNow = 1;

static const float PI = 3.14159265;

struct LineIn  { float3 pos : POSITION; float4 col : COLOR; };
struct LineOut { float4 pos : SV_Position; float4 col : COLOR; };
LineOut LineVS(LineIn i) {
    LineOut o;
    o.pos = mul(viewProj, float4(i.pos, 1));
    o.col = i.col;
    return o;
}
float4 LinePS(LineOut i) : SV_Target { return i.col; }

// DRAW (描画ごと。Renderer3D.cpp の draws_): x 物、y 材質、z 骨の行列の最初の行 (kNoBones: 休みの姿勢)、w 空き。
struct MeshIn  { float3 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; uint4 draw : DRAW; };
// ppos / pnrm: 物に付いた模様の場所と向き (プラグインの手 Surface の ppos・pn。天候の濡れの点や雪のまだら)。物の空間の
// 休みの姿勢の位置に world の軸ごとの大きさを掛けたもの (メートル): 物が動いても回っても変わらない - 模様が物に付いて動く
// (2026-12-09: 前はワールドの位置で、動く物の上を染みが滑った)。向きは同じ空間の法線 (どの面に貼るかを選ぶだけ)。
// tint: 描く色に掛ける rgb (草の束の 1 本ずつの色のばらつき: BundlePlace の r g b。ほかは 1)。
struct MeshOut { float4 pos : SV_Position; float3 nrm : NORMAL; float2 uv : TEXCOORD0; float3 wpos : TEXCOORD2; nointerpolation uint2 draw : DRAW;
                 float3 ppos : TEXCOORD3; float3 pnrm : TEXCOORD1; nointerpolation float3 tint : TINT; };
// 頂点 `i` (動かした後: 骨・形) を描く。`rest` / `restNrm`: その頂点の休みの姿勢 (頂点バッファのまま。模様の場所)。
MeshOut MeshAt(MeshIn i, float3 rest, float3 restNrm) {
    LoadPlace(i.draw.x);
    MeshOut o;
    float4 w = mul(world, float4(i.pos, 1));
    o.pos = mul(viewProj, w);
    o.nrm = mul(normalWorld, i.nrm);
    o.wpos = w.xyz;
    o.uv = i.uv;
    o.draw = i.draw.xy;
    o.tint = float3(1, 1, 1);
    const float3 scale = float3(length(world._11_21_31), length(world._12_22_32), length(world._13_23_33));  // (world の列 = 物の軸)
    o.ppos = rest * scale;
    o.pnrm = restNrm / max(scale, 1e-6);  // (伸ばした空間の法線: 大きさの逆数を掛ける)
    return o;
}
MeshOut MeshVS(MeshIn i) { return MeshAt(i, i.pos, i.nrm); }
)"  // (1 つのリテラルは 16 KB まで: 続きは隣のリテラルにつなぐ)
                                   R"(
// 草の束 (Renderer3D.h の BundleDraw)。束ごとの数 (b7: x 物、y 材質) と、置き場所の列 (t12: 1 つ = float4 2 つ。
// xyz 場所、w Y の回りの向き / x 大きさ、yzw 色の掛け算)。頂点を大きさで伸ばし、Y の回りに回して置き場所へ動かしてから、束の物の world。
// (DRAW のスロットは読まない)。風の揺れ (bundleSway: xz 曲げる向き × 強さ、y 速さ (回 / 秒)、w メッシュの高さ。bundleTime.x 秒):
// 頂点の高さ (メッシュの一番上で 1) の 2 乗で曲げる (根元は動かない)。少しはいつも傾け、残りは風下へ流れる大きなうねり
// (突風の帯: 草原一面がそろって波打つ。波の長さ 25 m ほど) と、束ごとの小さなそよぎ。曲がった所は法線も風下へ倒す
// (うねりが明るさの帯になって見える)。
// 遠い木の板 (bundleBoard: x 半径、y 下の端、z 上の端、w 方向の数。0: 板でない。Impostor.h): メッシュは板 (x -1..1・y 0..1)。
// 置き場所でカメラへ向けて立て、置いた向きから見た一番近い向きの四角の uv にする (BoardCell と同じ式)。
cbuffer Bundle : register(b7) { uint4 bundleDraw; float4 bundleSway; float4 bundleTime; float4 bundleBoard; };
Buffer<float4> places : register(t12);
// `time`: 揺れの時間 (秒。ふつうは bundleTime.x。速度の絵は前のフレームの時間でも: Velocity.h)。
MeshOut BundleAt(MeshIn i, uint iid, float time) {
    LoadPlace(bundleDraw.x);
    const float4 a = places.Load(iid * 2), b = places.Load(iid * 2 + 1);
    float s, c;
    sincos(a.w, s, c);
    if (bundleBoard.w > 0) {
        const float3 root = mul(world, float4(a.xyz, 1)).xyz;
        float3 toEye = float3(eye.x - root.x, 0, eye.z - root.z);
        const float len = length(toEye);
        toEye = len > 1e-4 ? toEye / len : float3(0, 0, 1);
        const float lx = c * toEye.x - s * toEye.z, lz = s * toEye.x + c * toEye.z;
        const float n = bundleBoard.w;
        float k = round(atan2(lx, lz) / (6.2831853 / n));
        k -= n * floor(k / n);
        const float3 right = float3(-toEye.z, 0, toEye.x);
        const float3 wp = root + (right * (i.pos.x * bundleBoard.x) + float3(0, lerp(bundleBoard.y, bundleBoard.z, i.pos.y), 0)) * b.x;
        MeshOut bo;
        bo.pos = mul(viewProj, float4(wp, 1));
        bo.nrm = normalize(toEye + float3(0, 1.5, 0));
        bo.wpos = wp;
        bo.uv = float2((k + i.uv.x) / n, i.uv.y);
        bo.draw = bundleDraw.xy;
        bo.tint = b.yzw;
        bo.ppos = wp;
        bo.pnrm = bo.nrm;
        return bo;
    }
    const float3 p = i.pos * b.x;
    float3 placed = float3(c * p.x + s * p.z, p.y, -s * p.x + c * p.z) + a.xyz;
    const float3 still = mul(world, float4(placed, 1)).xyz;  // (揺れる前: 模様は草に付いて揺れる)
    float3 n = float3(c * i.nrm.x + s * i.nrm.z, i.nrm.y, -s * i.nrm.x + c * i.nrm.z);
    if (any(bundleSway.xz != 0)) {
        const float h = saturate(i.pos.y / bundleSway.w);
        const float2 dir = normalize(bundleSway.xz);
        const float along = dot(a.xz, dir), across = dot(a.xz, float2(-dir.y, dir.x));
        const float T = time * bundleSway.y * 6.2831853;
        float gust = 0.5 + 0.5 * sin(T * 0.4 - along * 0.25 + 0.9 * sin(across * 0.06 + T * 0.07));
        gust *= gust;
        const float wave = 0.3 + 1.1 * gust + 0.15 * sin(T * 1.9 + a.x * 1.7 + a.z * 1.3);
        placed.xz += bundleSway.xz * (h * h * bundleSway.w * b.x * wave);
        n = normalize(n + float3(bundleSway.x, 0, bundleSway.z) * (1.6 * h * wave));
    }
    MeshOut o;
    float4 w = mul(world, float4(placed, 1));
    o.pos = mul(viewProj, w);
    o.nrm = mul(normalWorld, n);
    // 目から背を向けた法線は、目に垂直になるまで起こす (MeshPS は目に背を向けた法線を裏返す: 上を向いた草の法線が、
    // 葉の裏や目より高い葉では下を向き、草が暗くなっていた。2026-12-09)。
    const float3 nw = normalize(o.nrm), toEye = normalize(eye.xyz - w.xyz);
    const float facing = dot(nw, toEye);
    if (facing < 0.05) o.nrm = nw + (0.05 - facing) * toEye;
    o.wpos = w.xyz;
    o.uv = i.uv;
    o.draw = bundleDraw.xy;
    o.tint = b.yzw;
    o.ppos = still;
    o.pnrm = o.nrm;
    return o;
}
MeshOut BundleVS(MeshIn i, uint iid : SV_InstanceID) { return BundleAt(i, iid, bundleTime.x); }

// GPU スキニング (骨のあるメッシュ: Renderer3D.h の MeshDraw::bones)。骨の行列はフレームの全部の
// 描画の分を 1 回書く (Renderer3D.cpp の bones_)。1 本 = float4 3 つ (BoneMatrix: 3x4 の行。
// dot(行, float4(p, 1)))。頂点の骨とウェイトは 2 本目の頂点バッファ (スロット 2: R16G16B16A16_UINT と
// _UNORM)。式は Skinning.h (CPU の同じもの。テストが比べる) と同じ。
Buffer<float4> bones : register(t10);
static const uint kNoBones = 0xFFFFFFFF;
// Compute Shader で動かした頂点 (MorphCS の置き場所。DRAW.w が最初の頂点、kNoBones: メッシュの頂点のまま)。
// 頂点 1 つに float4 2 つ: (位置, 法線 x) (法線 y z, 0, 0)。
Buffer<float4> deformed : register(t11);
MeshIn Deformed(MeshIn i, uint vid) {
    if (i.draw.w == kNoBones) return i;
    const uint at = (i.draw.w + vid) * 2;
    const float4 a = deformed.Load(at), b = deformed.Load(at + 1);
    i.pos = a.xyz;
    i.nrm = float3(a.w, b.x, b.y);
    return i;
}
MeshOut DeformedMeshVS(MeshIn i, uint vid : SV_VertexID) { return MeshAt(Deformed(i, vid), i.pos, i.nrm); }
struct SkinnedMeshIn { float3 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; uint4 draw : DRAW; uint4 bone : BONES; float4 weight : WEIGHTS; };
// 頂点の骨 4 本とウェイトで混ぜた 3x4 の行列 (行 `row` からの骨の行列。Skinning.h の SkinMatrix)。
void BlendBones(uint row, uint4 bone, float4 weight, out float4 r0, out float4 r1, out float4 r2) {
    r0 = 0;
    r1 = 0;
    r2 = 0;
    [unroll] for (int k = 0; k < 4; ++k) {
        uint at = row + bone[k] * 3;
        r0 += weight[k] * bones.Load(at);
        r1 += weight[k] * bones.Load(at + 1);
        r2 += weight[k] * bones.Load(at + 2);
    }
}
// 骨で動かした頂点 (モデルの空間): ウェイトで混ぜた 3x4 の行列 (Skinning.h の SkinMatrix) を掛ける。
// 法線は 3x3 の部分で動かし、長さ 1 に直す (接線はピクセルシェーダーが作るので要らない)。
// 形を足した頂点 (DRAW.w) があれば、それから。
MeshIn Skin(SkinnedMeshIn i, uint vid) {
    MeshIn o;
    o.pos = i.pos;
    o.nrm = i.nrm;
    o.uv = i.uv;
    o.draw = i.draw;
    o = Deformed(o, vid);
    i.pos = o.pos;
    i.nrm = o.nrm;
    if (i.draw.z == kNoBones) return o;  // 休みの姿勢 (骨の行列を渡されなかった)
    float4 r0, r1, r2;
    BlendBones(i.draw.z, i.bone, i.weight, r0, r1, r2);
    float4 p = float4(i.pos, 1);
    o.pos = float3(dot(r0, p), dot(r1, p), dot(r2, p));
    float3 n = float3(dot(r0.xyz, i.nrm), dot(r1.xyz, i.nrm), dot(r2.xyz, i.nrm));
    o.nrm = dot(n, n) > 1e-20 ? normalize(n) : i.nrm;
    return o;
}
MeshOut SkinnedMeshVS(SkinnedMeshIn i, uint vid : SV_VertexID) { return MeshAt(Skin(i, vid), i.pos, i.nrm); }

// 1 = 光が当たる、0 = 影: `maps` のマップ `tile` (タイルは `grid` 列 x 行に並ぶ) の p での値
// (割り算の後: x, y -1..1、深度 0..1)。3 x 3 回見る。1 回ごとに 2 x 2 テクセルをすでに混ぜている
// (PCF)。タイルの中に収める。マップの外: 光が当たる。
float ShadowLook(Texture2D maps, float2 grid, float3 p, float tile, float texel, float bias) {
    float2 uv = p.xy * float2(0.5, -0.5) + 0.5;
    if (uv.x < 0 || uv.x > 1 || uv.y < 0 || uv.y > 1) return 1;
    float d = min(p.z, 1) - bias;  // マップの深度より奥: 全部の後ろ
    float2 corner = float2(tile - grid.x * floor(tile / grid.x), floor(tile / grid.x));
    float sum = 0;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            float2 t = clamp(uv + float2(x, y) * texel, texel, 1 - texel);
            sum += maps.SampleCmpLevelZero(shadowSampler, (corner + t) / grid, d);
        }
    }
    return sum / 9;
}

// 太陽: 点が目の前にある範囲まで届く、最初のマップ (1 枚か、カスケード: 近いものはくっきり)。
// 面から少しずらして引く (法線のずらし): 面が自分に影を落とさないように。最後のマップより奥:
// 光が当たる。
float SunShadow(float3 wpos, float3 n) {
    int count = (int)shadowInfo.x;
    float ahead = dot(wpos - eye.xyz, viewForward.xyz);
    [loop] for (int c = 0; c < count; ++c) {
        if (ahead <= sunInfo[c].x) {
            float4 p = mul(sunViewProj[c], float4(wpos + n * sunInfo[c].y, 1));
            return ShadowLook(sunMaps, atlas.xy, p.xyz / p.w, c, shadowInfo.y, sunInfo[c].z);
        }
    }
    return 1;
}

// 点光源 (点がある立方体の面: |x| |y| |z| の一番大きいもの。順は +X -X +Y -Y +Z -Z) か、
// スポット (マップ 1 枚)。透視のマップの深度は均等ではない: バイアスは距離とともに縮む。
float LocalShadow(int l, float3 wpos, float3 n) {
    float slice = lightShadow[l].x;
    if (slice < 0) return 1;
    float3 from = wpos - lightPos[l].xyz;
    if (lightPos[l].w < 1.5) {
        float3 a = abs(from);
        if (a.x >= a.y && a.x >= a.z) slice += from.x > 0 ? 0 : 1;
        else if (a.y >= a.z) slice += from.y > 0 ? 2 : 3;
        else slice += from.z > 0 ? 4 : 5;
    }
    float4 p = mul(localViewProj[(int)slice], float4(wpos + n * (lightShadow[l].y * length(from)), 1));
    if (p.w <= 1e-4) return 1;
    return ShadowLook(localMaps, atlas.zw, p.xyz / p.w, slice, shadowInfo.z, lightShadow[l].z / p.w);
}

float ShadowOf(int l, float3 wpos, float3 n) { return lightColor[l].w > 0.5 ? SunShadow(wpos, n) : LocalShadow(l, wpos, n); }
)";

constexpr char kShadersLast[] = R"(
// 点で、光がどれだけ残っているか (距離による弱まり / 円錐の外)と、どこから来るか (toLight)。
float FadeAt(int l, float3 wpos, out float3 toLight) {
    toLight = -lightDir[l].xyz;
    float fade = 1;
    if (lightPos[l].w > 0.5) {
        float3 d = lightPos[l].xyz - wpos;
        float dist = length(d);
        toLight = d / max(dist, 1e-4);
        float x = saturate(1 - dist / lightDir[l].w);
        fade = x * x;
        if (lightPos[l].w > 1.5) fade *= smoothstep(lightSpot[l].x, lightSpot[l].y, dot(-toLight, lightDir[l].xyz));
    }
    return fade;
}

// 点での光 1 つ: 届くもの (色 x 強さ x 弱まり) と、どこから来るか (toLight)。光の数値は
// Lighting.h が作る。
float3 LightAt(int l, float3 wpos, out float3 toLight) { return lightColor[l].rgb * FadeAt(l, wpos, toLight); }

// 面から目へ向かう光 (線形): 環境光 (全方向から。空のものは上から - 影の中でも) と、各光
// (拡散 + GGX のハイライト。影があればその影)。
float3 Shade(float3 albedo, float metal, float rough, float3 n, float3 v, float3 wpos) {
    float3 f0 = lerp(float3(0.04, 0.04, 0.04), albedo, metal);  // 正面から見たとき、面がどれだけ映すか
    float3 diffuse = albedo * (1 - metal);                       // 金属に拡散の色はない
    float a = rough * rough;
    float a2 = a * a;
    float nv = max(dot(n, v), 1e-4);
    float k = (rough + 1) * (rough + 1) / 8;
    // 環境光 (線形): 法線の側からの拡散 (下からの地面のもの .. 上からの空のもの) と、映り込み (Reflections.h: 空の環境マップと
    // 近くの反射プローブを、映った向きで粗さの段から読む)。
    float sky = 0.5 + 0.5 * n.y;
    float3 c = diffuse * lerp(ambientGround.rgb, ambientSky.rgb, sky) + Reflection(wpos, n, v, rough, f0);
    c *= aoNow;  // すき間の影は環境光にだけ (光の当たる所は暗くならない)
    int count = (int)lightInfo.x;
    [loop] for (int l = 0; l < count; ++l) {
        float3 toLight;
        float3 e = LightAt(l, wpos, toLight);
        float nl = saturate(dot(n, toLight));
        if (nl <= 0 || all(e <= 0)) continue;
        e *= ShadowOf(l, wpos, n);  // 影の無い光は 1
        float3 h = normalize(toLight + v);
        float nh = saturate(dot(n, h));
        float vh = saturate(dot(v, h));
        float dd = nh * nh * (a2 - 1) + 1;
        float D = a2 / (PI * dd * dd);                                     // GGX: h を向く微小な面がどれだけあるか
        float G = nl / (nl * (1 - k) + k) * (nv / (nv * (1 - k) + k));     // Smith: 隠れていないものの割合
        float3 F = f0 + (1 - f0) * pow(1 - vh, 5);                         // Schlick: 斜めから見るほどよく映す
        float3 spec = D * G * F / max(4 * nl * nv, 1e-4);
        // 強さ 1 の光が、白い面に正面から当たると 0.85 (光が入る前のシーンの見た目)。
        c += ((1 - F) * diffuse + PI * spec) * e * (nl * kDirectLightScale);
    }
    return c;
}

// 段を決める光 (アニメ塗り): 1 つ目の向きのある光 (太陽)。無ければ 1 つ目の光。光が無い: -1。
int ToonMainLight() {
    const int count = (int)lightInfo.x;
    [loop] for (int l = 0; l < count; ++l) {
        if (lightPos[l].w < 0.5) return l;
    }
    return count > 0 ? 0 : -1;
}
// 平らな環境光 (アニメ塗り: 向きで変わらない。空と地面の真ん中)。
float3 ToonAmbient() { return 0.5 * (ambientSky.rgb + ambientGround.rgb); }

// アニメ塗り (Toon.h。LoadToon の後): 明るい色 lit と影の色 shade (線形) を、光の当たりの段で混ぜる。影の色が暗さの下限
// (段を決める光が当たらない所も、影の色 x その光)。ほかの光は明るい色を段で足すだけ。リムは段を決める光で。
float3 ShadeToon(float3 lit, float3 shade, float3 n, float3 v, float3 wpos, float ao) {
    const bool cap = toonBand.z > 0.5;
    float3 c = lit * ToonAmbient() * lerp(1, ao, saturate(toonBand.w));
    float3 rim = 0;
    const int key = ToonMainLight();
    const int count = (int)lightInfo.x;
    [loop] for (int l = 0; l < count; ++l) {
        float3 toLight;
        const float3 e = LightAt(l, wpos, toLight);
        if (all(e <= 0)) continue;
        const float nl = dot(n, toLight);
        // (くっきりした段では自分の影のぶつぶつが目立つ: 法線の向きにもう少しずらして引く)
        const float shadow = nl > -0.3 ? ShadowOf(l, wpos + n * (lightColor[l].w > 0.5 ? sunInfo[0].y : 0.02), n) : 1;
        const float t = ToonBand((nl * 0.5 + 0.5) * shadow, toonBand.x, toonBand.y);
        const float3 light = ToonLightCap(e, cap) * kDirectLightScale;
        if (l == key) {
            c += lerp(shade, lit, t) * light;
            const float r = ToonRim(dot(n, v), toonRim.w, toonRimShape.x, toonRimShape.y) * ToonBacklight(toLight, v, toonRimShape.z, toonRimShape.w);
            rim = toonRim.rgb * e * (r * (toonLine.x > 0.5 ? 1 : t));  // (光の強さに比例: 暗い所で縁だけ光らない。1 を超えてよい)
        } else {
            c += lit * light * t;
        }
    }
    if (cap) c = min(c, max(lit, shade));
    return c + rim;
}

// 法線マップで曲げた法線。接線は、位置と UV がピクセルごとにどう変わるかから作る
// (「余接フレーム」): 頂点に接線は要らない。
float3 Bend(float3 n, MeshOut i) {
    float3 t = normalMap.Sample(baseSampler, i.uv).xyz * 2 - 1;  // (どの分岐よりも前にサンプルする)
    if (paint.w > 1.5) t.z = sqrt(saturate(1 - dot(t.xy, t.xy)));  // 2 チャンネル (BC5): z は x と y から作る
    float3 dp1 = ddx(i.wpos), dp2 = ddy(i.wpos);
    float2 du1 = ddx(i.uv), du2 = ddy(i.uv);
    if (paint.w < 0.5) return n;
    float3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
    float3 T = dp2perp * du1.x + dp1perp * du2.x;
    float3 B = dp2perp * du1.y + dp1perp * du2.y;  // V が増える向き: 絵の下へ
    float m = max(dot(T, T), dot(B, B));
    if (m < 1e-20) return n;  // 追うべき UV が無い
    float s = rsqrt(m);
    t.xy *= pbr.z;
    return normalize(T * (s * t.x) - B * (s * t.y) + n * t.z);  // マップの +Y は絵の上
}

// 面自身の色: 描く色 x 材質の色 x 絵。アルファは材質のモードで決まる
// (opaque: 絵のアルファで穴は開かない。mask: しきい値より下は穴。blend: 透ける)。
float4 Paint(MeshOut i) {
    float4 c = float4(ToLinear(color.rgb), color.a) * material;
    if (paint.x > 0.5) c *= baseMap.Sample(baseSampler, i.uv);
    if (paint.y > 0.5 && paint.y < 1.5) clip(c.a - paint.z);  // mask: 穴にするか、しないか
    if (paint.y < 1.5) c.a = color.a;                          // blend だけが、アルファで透ける
    return c;
}

float4 MeshPS(MeshOut i) : SV_Target {
    LodDither(i.pos, i.draw.x);
    LoadLook(i.draw);
    color.rgb *= i.tint;  // (草の 1 本ずつの色: 画面の色に掛ける。ほかは 1)
    aoNow = paint.y < 0.5 ? AmbientOcclusionAt(i.pos) : 1;  // (AO の深度は不透明の材質だけ: 穴の開く・透ける材質には掛けない)
    const float2 meshUv = i.uv;
    i.uv = i.uv * uvMove.xy + uvMove.zw;  // 材質の絵の繰り返しとずらし (どの絵も、法線の向きの計算も、この uv で)
    float4 base = Paint(i);
    // 見える側は、目に向いている側 (開いたモデルの裏側は、その側の面として光を受ける)。
    // 画面上の三角形の巻き方ではなく目から判断するので、鏡写しのモデルや反転した射影でも
    // 逆の側に光が当たることはない。
    float3 n = normalize(i.nrm);
    float3 toEye = normalize(eye.xyz - i.wpos);
    if (dot(n, toEye) < 0) n = -n;
    float rim = pow(1 - saturate(dot(n, toEye)), 2.5) * highlight.a;  // (形から。法線マップは使わない)
    float3 shape = n;  // (プラグインの手も、形から判断する)
    n = Bend(n, i);
    float4 mr = metalRoughMap.Sample(baseSampler, i.uv);
    if (pbr.w > 1.5) mr = mr.rrrr;  // 1 チャンネル (BC4): 灰色の値が両方になる
    float metal = pbr.x * (pbr.w > 0.5 ? mr.b : 1);
    float rough = clamp(pbr.y * (pbr.w > 0.5 ? mr.g : 1), 0.04, 1);
    float3 glow = emissive.rgb * (emissive.w > 0.5 ? emissionMap.Sample(baseSampler, i.uv).rgb : float3(1, 1, 1));
    MaterialHook(i, meshUv, shape, toEye, base, metal, rough, n, glow);  // 材質のシェーダー (.rmshader: MaterialShader.h。無い: 何もしない)
    Surface(base.rgb, rough, metal, i.wpos, shape, i.ppos, i.pnrm);  // プラグインが手を加える所 (RenderFrame::surface: 天候 の 濡れ)
    rough = clamp(rough, 0.04, 1);
    // 描き先は HDR の絵: 線形の光のまま書く (仕上げがトーンマップして画面の色にする。Renderer3D.h)。光なしの材質 (unlit): 色そのまま。
    // アニメ塗り (Toon.h): 影の色は自分で選んだ色 x 描く色 x 色の絵、または明るい色から自動で。金属・ラフネスは使わない。
    LoadToon(i.draw.y);
    const float3 picked = toonShade.rgb * ToLinear(color.rgb) * material.rgb * (paint.x > 0.5 ? baseMap.Sample(baseSampler, i.uv).rgb : float3(1, 1, 1));  // (分かれ道の前に読む)
    float3 lit;
    if (kMaterialUnlit) {
        lit = base.rgb;
    } else if (toonShade.w > 0.5) {
        const float3 shade = toonShade.w > 1.5 ? ToonAutoShade(base.rgb, toonTint.w, toonTint.rgb) : picked;
        lit = ShadeToon(base.rgb, shade, n, toEye, i.wpos, aoNow);
    } else {
        lit = Shade(base.rgb, metal, rough, n, toEye, i.wpos);
    }
    float3 rgb = Fogged(lit + glow, i.wpos);
    // 選択中: 縁 (面が目から背を向ける所) が光り、色は変わらない。
    return float4(lerp(rgb, ToLinear(highlight.rgb), rim), base.a);
}

// 床: 自分の色は無く、影だけ (上から見た) - 届いている光のうち一番暗いもの。
float4 FloorPS(MeshOut i) : SV_Target {
    LoadLook(i.draw);
    if (eye.y < 0) discard;  // 床の下から見ている
    float3 up = float3(0, 1, 0);
    float dark = 0;
    int count = (int)lightInfo.x;
    [loop] for (int l = 0; l < count; ++l) {
        if (lightColor[l].w < 0.5 && lightShadow[l].x < 0) continue;  // 影なし
        float3 toLight;
        float fade = FadeAt(l, i.wpos, toLight);
        float r = saturate(saturate(dot(up, toLight)) * fade * 4);
        if (r > 0) dark = max(dark, (1 - ShadowOf(l, i.wpos, up)) * r);
    }
    // (色と濃さは画面の色で決めたもの。線形の光の上で同じ暗さに見えるよう、残る光 1 - a を 2.2 乗する)
    return float4(ToLinear(color.rgb), 1 - pow(saturate(1 - color.a * dark), 2.2));
}

float4 ShadowVS(MeshIn i) : SV_Position {
    LoadPlace(i.draw.x);
    return mul(lightViewProj, mul(world, float4(i.pos, 1)));
}
float4 SkinnedShadowVS(SkinnedMeshIn i, uint vid : SV_VertexID) : SV_Position { return ShadowVS(Skin(i, vid)); }
float4 DeformedShadowVS(MeshIn i, uint vid : SV_VertexID) : SV_Position { return ShadowVS(Deformed(i, vid)); }

// シャドウマップのタイルを、残しておいた層 (動かないもの: 別のテクスチャの同じタイル) から
// そのまま敷き戻す。動くものを上に描く前に行う。ClearVS の三角形で描く。
Texture2D layerMap : register(t7);
float CopyDepthPS(float4 pos : SV_Position) : SV_Depth { return layerMap.Load(int3(pos.xy, 0)).r; }

// シャドウマップのタイルを消す: ビューポート全体を覆う三角形を深度 1 で描く (深度テストは
// オフ)。ClearDepthStencilView だと全タイルが消えてしまう。
float4 ClearVS(uint id : SV_VertexID) : SV_Position {
    float2 p = float2((id << 1) & 2, id & 2);
    return float4(p * float2(2, -2) + float2(-1, 1), 1, 1);
}
)";

// アニメ塗りの輪郭線 (Toon.h: 裏返しの殻)。物を法線の向きに太らせ、目に背を向けた面だけを線の色で描く (前を向いた面は
// 捨てる: 三角形の巻き方は信じない - MeshPS と同じ)。法線は同じ場所の頂点で平均したもの (頂点バッファ スロット 3 の
// OUTLINE。平均の無いメッシュは頂点の法線そのもの)。骨・形で動いた頂点は、休みの姿勢の法線から今の法線への回転と同じだけ
// 回す (ToonTurnLike)。太さ (toonLine): 1 画面 = 絵の高さに対する割合 (目からの距離によらない)、2 世界 = メートル。
constexpr char kOutlineHlsl[] = R"(
MeshOut OutlineAt(MeshIn moved, float3 restNrm, float3 edgeNrm) {
    MeshOut o = MeshAt(moved, moved.pos, moved.nrm);
    LoadToon(moved.draw.y);
    const float3 s = ToonTurnLike(restNrm, moved.nrm, edgeNrm);
    const float3 nw = normalize(mul(normalWorld, s));
    o.nrm = nw;
    if (toonLine.y > 1.5) {
        o.wpos += nw * toonLine.z;
        o.pos = mul(viewProj, float4(o.wpos, 1));
    } else if (toonLine.y > 0.5) {
        const float2 size = max(screenSize.xy, float2(1, 1));
        const float2 d = mul(viewProj, float4(nw, 0)).xy * size;  // (法線の向きをピクセルの上で)
        const float len = length(d);
        if (len > 1e-6) o.pos.xy += d / len * (2 * toonLine.z * size.y) / size * o.pos.w;
    }
    return o;
}
struct OutlineIn { float3 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; uint4 draw : DRAW; float3 edgeNrm : OUTLINE; };
struct SkinnedOutlineIn { float3 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; uint4 draw : DRAW; uint4 bone : BONES; float4 weight : WEIGHTS;
                          float3 edgeNrm : OUTLINE; };
MeshIn PlainOf(OutlineIn i) {
    MeshIn m;
    m.pos = i.pos;
    m.nrm = i.nrm;
    m.uv = i.uv;
    m.draw = i.draw;
    return m;
}
MeshOut OutlineVS(OutlineIn i) { return OutlineAt(PlainOf(i), i.nrm, i.edgeNrm); }
MeshOut DeformedOutlineVS(OutlineIn i, uint vid : SV_VertexID) { return OutlineAt(Deformed(PlainOf(i), vid), i.nrm, i.edgeNrm); }
MeshOut SkinnedOutlineVS(SkinnedOutlineIn i, uint vid : SV_VertexID) {
    SkinnedMeshIn k;
    k.pos = i.pos;
    k.nrm = i.nrm;
    k.uv = i.uv;
    k.draw = i.draw;
    k.bone = i.bone;
    k.weight = i.weight;
    return OutlineAt(Skin(k, vid), i.nrm, i.edgeNrm);
}
// 線の色。切り抜きの材質は同じ所に穴を開ける。「線を光で暗くする」: 段を決める光の当たり (段) と平らな環境光で暗く。
float4 OutlinePS(MeshOut i) : SV_Target {
    LodDither(i.pos, i.draw.x);
    LoadLook(i.draw);
    LoadToon(i.draw.y);
    const float3 toEye = normalize(eye.xyz - i.wpos);
    const float3 n = normalize(i.nrm);
    if (dot(n, toEye) > 0) discard;  // (殻の前の面: 物を隠さない)
    i.uv = i.uv * uvMove.xy + uvMove.zw;
    Paint(i);  // (切り抜き: しきい値より下は穴)
    float3 light = ToonAmbient();
    const int key = ToonMainLight();
    if (key >= 0) {
        float3 toLight;
        const float3 e = LightAt(key, i.wpos, toLight);
        light += ToonLightCap(e, toonBand.z > 0.5) * kDirectLightScale * ToonBand(dot(n, toLight) * 0.5 + 0.5, toonBand.x, toonBand.y);
    }
    const float3 c = toonLineColor.rgb * lerp(float3(1, 1, 1), saturate(light), saturate(toonLine.w));
    return float4(Fogged(c, i.wpos), 1);
}
)";

constexpr char kTerrainHlsl[] = R"(
// 地形の塗り分け (Renderer3D.h の TerrainLook。docs/TERRAIN.md 5-4)。分かれ道 (層の重みが 0 か) の中で絵を読むので、
// 絵の傾き (ddx / ddy) は先に出して SampleGrad で読む。層の絵は 1 枚ずつ結ぶ (テクスチャの配列にしない: 層ごとに
// 大きさや圧縮が違ってよい)。DRAW.y がその数値 (Renderer3D.cpp の AddTerrain): 見出し (x: 層の数)・繰り返しの大きさ
// 2 つ (層 0..3・4..7。m)・層ごとの材質 5 つずつ (LoadLook と同じ並び: 色・絵の印・金属 / ラフネス・発光・絵の繰り返し)。
// 見出しの y: 崖で横からも貼る層の bit (triplanar。段階 9)。z: 粗い絵の点の間 (stride)、w: 1 = 区画の絵がある (段階 10 の残り)。
// 地形の絵 (Renderer3D.h の GpuTerrainMaps): 地形全体の粗い絵 (stride 点おき) と、近くの区画の絵 (区画 1 つ = 65 x 65 点を
// テクスチャの配列の 1 枚に) と、区画の表 (区画ごとに 配列の番号 + 1。0: 無い)。区画の絵があればそれを、無ければ粗い絵を読む。
Texture2D splatA : register(t12);              // 層 0..3 の重み (粗い絵: 粗い点ごとに 1 テクセル)
Texture2D splatB : register(t13);              // 層 4..7
Texture2DArray pageSplatA : register(t48);     // 区画の絵の重み (層 0..3)
Texture2DArray pageSplatB : register(t49);     // 層 4..7
Texture2D<uint> terrainPages : register(t50);  // 区画の表
Texture2D layerBase[8] : register(t14);        // 層ごとの色の絵 (sRGB)
Texture2D layerMetalRough[8] : register(t22);  // b: 金属、g: 粗さ
Texture2D layerNormal[8] : register(t30);      // 接線空間
Texture2D layerEmission[8] : register(t38);    // sRGB
SamplerState splatSampler : register(s2);      // 端で止まる・線形 (重み)

static const int kPagePoints = 65;  // 区画の絵の 1 辺の点 (区画の 64 マス + 1)
// 点 p (地形の点の単位) を持つ区画と、その区画の絵の番号 + 1 (0: 無い)。区画の絵は区画の角の点から 65 点なので、点の間の
// 線形も 1 枚の中で読める (最後の区画は 65 点を持つ: 表の端で止める)。
uint TerrainPageAt(float2 p, out int2 chunk) {
    uint w = 0, h = 0;
    terrainPages.GetDimensions(w, h);
    chunk = clamp(int2(floor(p)) / (kPagePoints - 1), int2(0, 0), int2(max(w, 1u), max(h, 1u)) - 1);
    return w > 0 ? terrainPages.Load(int3(chunk, 0)) : 0;
}
// 区画の絵の中の読む場所 (テクスチャの座標と配列の番号)。
float3 PageUv(float2 p, int2 chunk, uint page) { return float3((p - chunk * (kPagePoints - 1) + 0.5) / kPagePoints, page - 1); }

// 面に沿った向き (高さの格子: 絵の右 = +X、絵の上 = +Z)。真横を向いた面でも長さ 0 にしない。
float3 AlongGround(float3 axis, float3 n, float3 other) {
    float3 t = axis - n * dot(n, axis);
    return dot(t, t) > 1e-8 ? normalize(t) : normalize(cross(n, other));
}

// 層 k の絵を、場所 uv (傾き dx, dy) と、その貼り方の面に沿った向き (T: 絵の右、B: 絵の上) で読む。m: 層の材質の数値。
void ReadLayer(uint k, uint m, float2 uv, float2 dx, float2 dy, float3 T, float3 B, float3 shape,
               out float3 c, out float4 mr, out float3 bent, out float3 e) {
    const float4 mColor = things.Load(m), mPaint = things.Load(m + 1), mPbr = things.Load(m + 2), mGlow = things.Load(m + 3);
    c = mColor.rgb;
    if (mPaint.x > 0.5) c *= layerBase[k].SampleGrad(baseSampler, uv, dx, dy).rgb;
    mr = float4(1, 1, 1, 1);
    if (mPbr.w > 0.5) mr = layerMetalRough[k].SampleGrad(baseSampler, uv, dx, dy);
    if (mPbr.w > 1.5) mr = mr.rrrr;  // 1 チャンネル (BC4)
    float3 t = float3(0, 0, 1);
    if (mPaint.w > 0.5) {
        t = layerNormal[k].SampleGrad(baseSampler, uv, dx, dy).xyz * 2 - 1;
        if (mPaint.w > 1.5) t.z = sqrt(saturate(1 - dot(t.xy, t.xy)));  // 2 チャンネル (BC5)
        t.xy *= mPbr.z;
    }
    bent = normalize(T * t.x + B * t.y + shape * t.z);
    e = mGlow.rgb;
    if (mGlow.w > 0.5) e *= layerEmission[k].SampleGrad(baseSampler, uv, dx, dy).rgb;
}

float4 TerrainPS(MeshOut i) : SV_Target {
    LoadLook(i.draw);  // (物の色と縁の光。層の材質はここで層ごとに読む)
    aoNow = AmbientOcclusionAt(i.pos);
    const uint at = i.draw.y;
    const float4 head = things.Load(at);
    const float4 tileA = things.Load(at + 1), tileB = things.Load(at + 2);
    const float tiles[8] = {tileA.x, tileA.y, tileA.z, tileA.w, tileB.x, tileB.y, tileB.z, tileB.w};
    // 重み: 頂点の UV (0..1) の端と端が地形の端の点 (テクセルの真ん中: 頂点の点と同じ所)。絵が無い: どこも 0 (層 0 にする)。
    uint ww = 0, wh = 0;
    splatA.GetDimensions(ww, wh);
    const float2 size = float2(max(ww, 1), max(wh, 1));
    const float stride = max(head.z, 1);
    const float2 p = i.uv * (size - 1) * stride;  // (地形の点の単位)
    float4 wa, wb;
    int2 chunk;
    const uint page = head.w > 0.5 ? TerrainPageAt(p, chunk) : 0;
    [branch] if (page > 0) {
        const float3 puv = PageUv(p, chunk, page);
        wa = pageSplatA.SampleLevel(splatSampler, puv, 0);
        wb = pageSplatB.SampleLevel(splatSampler, puv, 0);
    } else {
        const float2 wuv = (p / stride + 0.5) / size;
        wa = splatA.SampleLevel(splatSampler, wuv, 0);
        wb = splatB.SampleLevel(splatSampler, wuv, 0);
    }
    float w[8] = {wa.r, wa.g, wa.b, wa.a, wb.r, wb.g, wb.b, wb.a};
    const int count = (int)head.x;
    float sum = 0;
    [unroll] for (int k = 0; k < 8; ++k) {
        if (k >= count) w[k] = 0;
        sum += w[k];
    }
    if (sum < 1e-4) {
        w[0] = 1;
        sum = 1;
    }
    // 見える側と縁の光は MeshPS と同じ (形から)。
    float3 shape = normalize(i.nrm);
    const float3 toEye = normalize(eye.xyz - i.wpos);
    if (dot(shape, toEye) < 0) shape = -shape;
    const float rim = pow(1 - saturate(dot(shape, toEye)), 2.5) * highlight.a;
    // 層の絵の場所: ワールドの (x, -z) (上から見て絵が裏返らない)。傾きは分かれ道の前に。
    const float2 ground = float2(i.wpos.x, -i.wpos.z);
    const float2 gx = ddx(ground), gy = ddy(ground);
    const float3 T = AlongGround(float3(1, 0, 0), shape, float3(0, 0, 1));
    const float3 B = AlongGround(float3(0, 0, 1), shape, float3(-1, 0, 0));  // (絵の v は -Z 向き: マップの +Y は +Z)
    // 崖 (triplanar): 横からの 2 つの貼り方 (X の向きの面: 絵 = (z, -y)、Z の向きの面: 絵 = (x, -y))。面の向きで混ぜる。
    const uint sideMask = (uint)head.y;
    float3 tw = pow(abs(shape), 4);
    tw /= max(dot(tw, float3(1, 1, 1)), 1e-6);
    const bool steep = tw.y < 0.98;
    const float2 sideX = float2(i.wpos.z, -i.wpos.y), sideZ = float2(i.wpos.x, -i.wpos.y);
    const float2 sxdx = ddx(sideX), sxdy = ddy(sideX), szdx = ddx(sideZ), szdy = ddy(sideZ);
    const float3 TX = AlongGround(float3(0, 0, 1), shape, float3(0, 1, 0)), BX = AlongGround(float3(0, 1, 0), shape, float3(0, 0, 1));
    const float3 TZ = AlongGround(float3(1, 0, 0), shape, float3(0, 1, 0)), BZ = AlongGround(float3(0, 1, 0), shape, float3(1, 0, 0));
    float3 albedo = 0, bent = 0, glow = 0;
    float metal = 0, rough = 0;
    [unroll] for (int k = 0; k < 8; ++k) {
        const float wk = w[k] / sum;
        [branch] if (wk > 0) {
            const uint m = at + 3 + k * kSurfaceFloat4s;
            const float4 mPbr = things.Load(m + 2), mMove = things.Load(m + 4);
            const float2 scale = mMove.xy / max(tiles[k], 1e-3);
            float3 c, n, e;
            float4 mr;
            ReadLayer(k, m, ground * scale + mMove.zw, gx * scale, gy * scale, T, B, shape, c, mr, n, e);
            [branch] if (steep && ((sideMask >> k) & 1u) != 0) {
                float3 c2, n2, e2;
                float4 mr2;
                const float top = tw.y;
                c *= top, mr *= top, n *= top, e *= top;
                ReadLayer(k, m, sideX * scale + mMove.zw, sxdx * scale, sxdy * scale, TX, BX, shape, c2, mr2, n2, e2);
                c += tw.x * c2, mr += tw.x * mr2, n += tw.x * n2, e += tw.x * e2;
                ReadLayer(k, m, sideZ * scale + mMove.zw, szdx * scale, szdy * scale, TZ, BZ, shape, c2, mr2, n2, e2);
                c += tw.z * c2, mr += tw.z * mr2, n += tw.z * n2, e += tw.z * e2;
            }
            albedo += wk * c;
            metal += wk * mPbr.x * mr.b;
            rough += wk * mPbr.y * mr.g;
            bent += wk * n;
            glow += wk * e;
        }
    }
    const float3 n = dot(bent, bent) > 1e-12 ? normalize(bent) : shape;
    float3 base = ToLinear(color.rgb) * albedo;
    rough = clamp(rough, 0.04, 1);
    // プラグインの手 (天候の濡れ): モデルと同じ。地形は動かないので、模様の場所もワールド (積もった雪の層とそろう)。
    Surface(base, rough, metal, i.wpos, shape, i.wpos, shape);
    rough = clamp(rough, 0.04, 1);
    const float3 rgb = Fogged(Shade(base, metal, rough, n, toEye, i.wpos) + glow, i.wpos);  // (線形の光: MeshPS と同じ)
    return float4(lerp(rgb, ToLinear(highlight.rgb), rim), 1);
}
)";

// CDLOD の地形 (Renderer3D.h の PatchDraw。docs/TERRAIN.md 段階 10)。格子の頂点 (i, 0, j) を節 (patchNodes: float4 2 つ。
// x, z 角の点・step 格子の 1 マスの点の数・quads / 寄せ始め・寄せ終わりの距離) の点へ動かし、高さ (R16: 0..1 を
// low..low + range に) で持ち上げる。目までの距離で奇数の格子点を 1 つ粗い格子へ寄せる (Strugar)。高さは点 4 つの間を
// 線形に (寄せの途中は点の間に来る)。uv は地形全体の 0..1 (重みの絵の場所: 区画のメッシュと同じ)。
// 高さの読み方 (段階 10 の残り): 格子の 1 マスが粗い絵の点の間 (stride) より細かい節は、区画の絵があればその点を、無ければ
// 粗い絵の線形を読む。stride 以上の節は粗い絵だけ (頂点は stride の倍数の点: 区画の絵と同じ高さ)。向きは、細かい節は
// 点 1 つ離れた差から、粗い節は stride 離れた差から。
// patchDraw: x 物、y 地形の数値 (TerrainPS の DRAW.y)、z この描画の最初の節。patchGrid: x マス (m)、y 低い、z 範囲 (m)、
// w 1 = 区画の絵がある。patchSize: xy 地形の点の数、z 1 = 穴の絵あり、w 粗い絵の点の間 (stride)。
constexpr char kPatchHlsl[] = R"(
cbuffer Patch : register(b8) { uint4 patchDraw; float4 patchGrid; float4 patchSize; };
Buffer<float4> patchNodes : register(t13);
Texture2D<float> heightMap : register(t46);        // 粗い絵の高さ
Texture2D<float> holeMap : register(t47);          // 粗い絵の穴
Texture2DArray<float> pageHeights : register(t51); // 区画の絵の高さ
Texture2DArray<float> pageHoles : register(t52);   // 区画の絵の穴

// 粗い絵の点 c (粗い点の単位) の高さ (0..1)。
float CoarsePoint(int2 c) {
    uint w = 0, h = 0;
    heightMap.GetDimensions(w, h);
    return heightMap.Load(int3(clamp(c, int2(0, 0), int2(w, h) - 1), 0));
}
// 地形の点 q の高さ (0..1)。fine: 区画の絵を読んでよい (無ければ粗い絵の線形)。
float HeightPoint(int2 q, bool fine) {
    q = clamp(q, int2(0, 0), int2(patchSize.xy) - 1);
    const float stride = max(patchSize.w, 1);
    [branch] if (fine && patchGrid.w > 0.5) {
        int2 chunk;
        const uint page = TerrainPageAt(float2(q), chunk);
        if (page > 0) return pageHeights.Load(int4(q - chunk * (kPagePoints - 1), page - 1, 0));
    }
    const float2 s = float2(q) / stride, c = floor(s), f = s - c;
    const int2 k = int2(c);
    const float h0 = lerp(CoarsePoint(k), CoarsePoint(k + int2(1, 0)), f.x);
    const float h1 = lerp(CoarsePoint(k + int2(0, 1)), CoarsePoint(k + int2(1, 1)), f.x);
    return lerp(h0, h1, f.y);
}
float HeightAt(float2 p, bool fine) {
    const float2 c = floor(p), f = p - c;
    const int2 q = int2(c);
    const float h0 = lerp(HeightPoint(q, fine), HeightPoint(q + int2(1, 0), fine), f.x);
    const float h1 = lerp(HeightPoint(q + int2(0, 1), fine), HeightPoint(q + int2(1, 1), fine), f.x);
    return lerp(h0, h1, f.y) * patchGrid.z + patchGrid.y;
}

MeshOut PatchVS(MeshIn i, uint iid : SV_InstanceID) {
    LoadPlace(patchDraw.x);
    const uint node = (patchDraw.z + iid) * 2;
    const float4 a = patchNodes.Load(node), b = patchNodes.Load(node + 1);
    const float2 last = patchSize.xy - 1;
    const float stride = max(patchSize.w, 1);
    const bool fine = a.z < stride;  // (格子の 1 マスが粗い絵の点の間より細かい: 区画の絵を読む)
    const float apart = fine ? 1 : stride;  // 向きを測る点の間
    float2 g = i.pos.xz;
    float2 p = min(a.xy + g * a.z, last);
    // 寄せ: 寄せる前の場所の目までの距離で。
    const float3 before = mul(world, float4(p.x * patchGrid.x, HeightAt(p, fine), p.y * patchGrid.x, 1)).xyz;
    const float k = b.y > b.x ? saturate((distance(before, eye.xyz) - b.x) / (b.y - b.x)) : 0;
    g -= frac(g * 0.5) * 2 * k;
    p = min(a.xy + g * a.z, last);
    const float h = HeightAt(p, fine);
    const float hx = HeightAt(p + float2(apart, 0), fine) - HeightAt(p - float2(apart, 0), fine);
    const float hz = HeightAt(p + float2(0, apart), fine) - HeightAt(p - float2(0, apart), fine);
    MeshOut o;
    const float4 w = mul(world, float4(p.x * patchGrid.x, h, p.y * patchGrid.x, 1));
    o.pos = mul(viewProj, w);
    o.nrm = mul(normalWorld, normalize(float3(-hx, 2 * apart * patchGrid.x, -hz)));
    o.wpos = w.xyz;
    o.uv = p / max(last, 1);
    o.draw = patchDraw.xy;
    o.tint = float3(1, 1, 1);
    o.ppos = o.wpos;  // (TerrainPS はワールドの位置を使う)
    o.pnrm = o.nrm;
    return o;
}

// 穴: その場所の三角形 (TerrainData.h と同じ分け方: x の割合 >= z の割合なら (c, c + (1, 1), c + (1, 0))、他は
// (c, c + (0, 1), c + (1, 1))) の角に穴の点があれば捨てる。粗い節でも点 1 つの細かさで穴が開く。区画の絵の無い所 (遠く) は
// 粗い絵の点の三角形で (穴は stride 点の細かさ)。
bool HoleOf(float2 p, uint page, int2 chunk) {
    const float2 c = floor(p), f = p - c;
    const int2 third = f.x >= f.y ? int2(1, 0) : int2(0, 1);
    int2 q = int2(c);
    if (page > 0) {
        q = clamp(q - chunk * (kPagePoints - 1), int2(0, 0), int2(kPagePoints - 2, kPagePoints - 2));
        const float z = page - 1;
        return pageHoles.Load(int4(q, z, 0)) > 0.5 || pageHoles.Load(int4(q + int2(1, 1), z, 0)) > 0.5 || pageHoles.Load(int4(q + third, z, 0)) > 0.5;
    }
    uint w = 0, h = 0;
    holeMap.GetDimensions(w, h);
    const int2 top = int2(w, h) - 1;
    return holeMap.Load(int3(clamp(q, int2(0, 0), top), 0)) > 0.5 || holeMap.Load(int3(clamp(q + int2(1, 1), int2(0, 0), top), 0)) > 0.5 ||
           holeMap.Load(int3(clamp(q + third, int2(0, 0), top), 0)) > 0.5;
}
float4 PatchPS(MeshOut i) : SV_Target {
    if (patchSize.z > 0.5) {
        const float2 p = i.uv * (patchSize.xy - 1);
        int2 chunk = int2(0, 0);
        const uint page = patchGrid.w > 0.5 ? TerrainPageAt(p, chunk) : 0;
        if (HoleOf(page > 0 ? p : p / max(patchSize.w, 1), page, chunk)) discard;
    }
    return TerrainPS(i);
}
)";

// プラグインの手は無し: 面はそのまま。
constexpr char kNoSurface[] = R"(
void Surface(inout float3 albedo, inout float rough, float metal, float3 wpos, float3 n, float3 ppos, float3 pn) {}
)";

// 材質のシェーダーは無し (MaterialShader.h の AssembleMaterial と同じ形): 面はそのまま、光を当てる。
constexpr char kNoMaterial[] = R"(
static const bool kMaterialUnlit = false;
void MaterialHook(MeshOut i, float2 meshUv, float3 shape, float3 toEye, inout float4 base, inout float metal, inout float rough,
                  inout float3 n, inout float3 glow) {}
)";

}  // namespace

// ブレンドシェイプとスキニング (docs/ANIMATION.md 7-2-2・7-3): 頂点を 1 フレームに 1 回動かす Compute Shader (cs_5_0)。
// 頂点 1 つに 1 本のスレッド。1. 形: 形ごとに「動く頂点の範囲 (最初・数)」と差 (位置 3・法線 3 の float) の場所と重みを
// active で受け取り、範囲に入っていれば 重み x 差 を足す。法線は足した後に長さを 1 に (space3d::MorphVertex と同じ式)。
// 2. 骨 (仕事の z が kNoBones でない): 頂点の骨 4 本とウェイト (SkinVertex: u16 x 4 + unorm16 x 4) で、骨の行列 (3x4) を
// 混ぜて掛ける (頂点シェーダーの Skin と同じ式)。1 回の Dispatch が 1 つのメッシュの描画全部 (y が仕事の番号)。
// 結果はフレームの置き場所の 仕事の w + 頂点の番号 に (float4 2 つ)。描くときは DeformedMeshVS / DeformedShadowVS が
// 読むだけ (影の地図を何回描いてもスキニングは 1 回)。
const char kMorphCsHlsl[] = R"(
ByteAddressBuffer baseVertices : register(t0);   // MeshVertex (位置 3・法線 3・UV 2 の float = 32 バイト)
ByteAddressBuffer deltas : register(t1);         // 形の差 (頂点ごとに位置 3・法線 3 の float)
Buffer<uint4> active : register(t2);             // 形ごと: 最初の頂点・頂点の数・差の場所 (float の番号)・重み (asuint)
ByteAddressBuffer skinWeights : register(t3);    // SkinVertex (16 バイト / 頂点)
Buffer<float4> skinBones : register(t4);          // フレームの骨の行列 (3 つの float4 で 1 本。頂点シェーダーの bones と同じ)
Buffer<uint4> jobs : register(t5);                // 描画ごと: 形の表の最初・形の数・骨の行列の行 (kNoBones: 掛けない)・置き場所の最初の頂点
RWBuffer<float4> outVertices : register(u0);
static const uint kNoBones = 0xFFFFFFFF;
cbuffer MorphFrame : register(b0) {
    uint vertexCount;
    uint jobFirst;
    uint vertexFirst;  // この Dispatch の最初の頂点 (x は 65535 グループまでなので、大きなメッシュは何回かに分ける)
    uint morphPad;
};
[numthreads(64, 1, 1)]
void MorphCS(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID) {
    const uint v = vertexFirst + group.x * 64 + thread.x;
    if (v >= vertexCount) return;
    const uint4 job = jobs[jobFirst + group.y];
    const uint at = v * 32;
    float3 p = asfloat(baseVertices.Load3(at));
    float3 n = asfloat(baseVertices.Load3(at + 12));
    float3 dn = float3(0, 0, 0);
    bool bent = false;
    for (uint k = job.x; k < job.x + job.y; ++k) {
        const uint4 a = active[k];
        if (v < a.x || v >= a.x + a.y) continue;
        const float w = asfloat(a.w);
        const uint o = (a.z + (v - a.x) * 6) * 4;
        p += w * asfloat(deltas.Load3(o));
        const float3 e = asfloat(deltas.Load3(o + 12));
        if (any(e != 0)) {
            dn += w * e;
            bent = true;
        }
    }
    if (bent) {
        const float3 m = n + dn;
        const float len = length(m);
        if (len > 1e-6) n = m / len;
    }
    if (job.z != kNoBones) {
        const uint4 sw = skinWeights.Load4(v * 16);
        const uint bone[4] = {sw.x & 0xffff, sw.x >> 16, sw.y & 0xffff, sw.y >> 16};
        const float weight[4] = {(sw.z & 0xffff) / 65535.0, (sw.z >> 16) / 65535.0, (sw.w & 0xffff) / 65535.0, (sw.w >> 16) / 65535.0};
        float4 r0 = 0, r1 = 0, r2 = 0;
        [unroll] for (int k = 0; k < 4; ++k) {
            const uint b = job.z + bone[k] * 3;
            r0 += weight[k] * skinBones[b];
            r1 += weight[k] * skinBones[b + 1];
            r2 += weight[k] * skinBones[b + 2];
        }
        const float4 h = float4(p, 1);
        p = float3(dot(r0, h), dot(r1, h), dot(r2, h));
        const float3 sn = float3(dot(r0.xyz, n), dot(r1.xyz, n), dot(r2.xyz, n));
        if (dot(sn, sn) > 1e-20) n = normalize(sn);
    }
    const uint o = (job.w + v) * 2;
    outVertices[o] = float4(p, n.x);
    outVertices[o + 1] = float4(n.y, n.z, 0, 0);
}
)";

const char kDirectionMapHlsl[] = R"(
// 向きの地図 (RenderFrame::mapDirections): 隠れた形 (RenderFrame::mapShapes) の深度を、各向きから
// 見たもの。タイルを 1 枚のテクスチャに並べる (Lighting.h の PlanCover、RendererShaders.h の
// DirectionMapConstants)。
cbuffer DirectionMaps : register(b6) {
    float4x4 mapViewProj[8];  // ワールド -> 地図 (x, y -1..1 は向きに直角、深度 0..1 は向きに沿う)
    float4 mapInfo[8];        // x: 1 = ある、y, z: そのタイルの左、上 (ピクセル)、w: 深度の範囲 (ワールド)
    float4 mapSize;           // x: 地図 1 枚の大きさ (ピクセル)、y: 数
    float4 mapReach;          // x: まわりの円の半径 (ワールド)、y: 柔らかさ (ワールド)、z: 1 = 焼いた割合 (directionReach) がある、w: 同じ高さの幅
};
Texture2D directionMaps : register(t8);
// 焼いた割合 (ReachCS): テクセルごとに 2 つの uint - x: 下の 8 ビット: そのテクセルの形の上から見た割合 (0 .. 255)、上の 24 ビット:
// 形の上の深度 (斜面のずらしを戻したもの。0xffffff: 何も無い)。y: 下の 8 ビット: まわりで一番奥の形 (屋根の下の地面など) の上から
// 見た割合、次の 8 ビット: 形が何も無い所の割合 (どの形より後ろの点の割合)、上の 16 ビット: 一番奥の深さ - 形の上の深さ (cm)。
Texture2D<uint2> directionReach : register(t53);
// 覚え (MemoryCS。RenderFrame::mapMemory): テクセルごとに x: 今の地図の深度 (float のビット。0: 覚えが無い)、y: 上の 20 ビット:
// 一番下の動かない面 (地面) の深度、下の 12 ビット: その面にこれまで届いた割合。
Texture2D<uint2> directionMemory : register(t54);

// 地図 `k` の線に沿って、最初の隠れた形から点がどれだけ先にあるか (ワールドの単位。< 0: その
// 手前)。`p`: 地図の行列を点に掛けたもの。線上に何もない、または地図の外: ずっと手前。
float MapPastAt(int k, float4 p) {
    float2 uv = p.xy * float2(0.5, -0.5) + 0.5;
    if (uv.x < 0 || uv.x >= 1 || uv.y < 0 || uv.y >= 1) return -1e30;
    float d = directionMaps.Load(int3(uv * mapSize.x + mapInfo[k].yz, 0)).r;
    return d >= 1 ? -1e30 : (p.z - d) * mapInfo[k].w;
}
// 地図 `k` の点 `p` に、向きに沿って降る物がどれだけ届いたか (0 .. 1。`soft`: 形の手前で「届く」から「届かない」へ移る幅 m)。
// 点が地面 (覚えのある面) のすぐ上なら、今覆われているかではなく、これまで届いた割合: 物がどいた跡は乾いた所から始まり、
// 物がかぶさった所は届いたまま残る。物の上や物の横の点は今の地図で (物と一緒に動く)。`keep`: 覚えを使う割合 (上向きの面 1)。
// 2026-12-23: 前は今の地図だけで、物を動かすとまわりの地面の濡れた点が増えたり消えたりした。
float MapKeptAt(int k, float4 p, float soft, float keep) {
    const float2 uv = p.xy * float2(0.5, -0.5) + 0.5;
    if (uv.x < 0 || uv.x >= 1 || uv.y < 0 || uv.y >= 1) return 1;
    const uint2 m = directionMemory.Load(int3(uv * mapSize.x + mapInfo[k].yz, 0));
    if (m.x == 0) return saturate((soft - MapPastAt(k, p)) / soft);  // (覚えが無い: 今の地図だけで)
    const float range = mapInfo[k].w;
    const float open = m.x >= 0x3f800000u ? 1 : saturate((soft - (p.z - asfloat(m.x)) * range) / soft);  // (何も無い: 1)
    const float above = ((m.y >> 12) / 1048575.0 - p.z) * range;  // 点が地面のどれだけ上か (m)
    const float held = (m.y & 4095u) / 4095.0 * saturate((soft + above) / soft);
    return lerp(open, held, keep * saturate((0.35 - above) / 0.15));
}
float MapPast(int k, float3 w) {
    if (k < 0 || mapInfo[k].x < 0.5) return -1e30;
    return MapPastAt(k, mul(mapViewProj[k], float4(w, 1)));
}
// 地図 `k` の点 `p` (地図の行列を掛けたもの) のまわり mapReach.x の円 (地図の面の上) で、点より手前 (向きに沿って
// mapReach.y より前) に形が無い所の割合 (真ん中を重く。ReachCS が地図を描いたときに焼いたもの)。焼いたのは各テクセルの
// 形の上と、まわりで一番奥の形の上の 2 つの高さから見た割合なので、点がそのどちらかの上にあるときだけ使える: まわり
// 4 テクセルのうち、点の高さ (深度の差が向きに沿って mapReach.w より小さい) の物を線形に混ぜる (屋根の縁と地面を混ぜない)。
// 点がまわりのどの形よりも後ろなら、形の無い所だけが開いている。
// 点がテクセルの形よりずっと手前 (何も無い所・地図は斜めに見える面ほど奥に描くので、丸い物の横は地図の面より 1 m ほど手前に
// なる) なら、そこは開いている (1) として混ぜる - その所では点より手前に形が無い。
// 形と形の間の高さの点 (屋根の下の机など) は、一番奥の高さの割合で答える (屋根の下の奥ではどちらも 0。縁でほぼ同じ)。
// 焼いていない (Compute Shader を作れなかった・求められていない): -1。
// 2026-12-20: 気候の雪で、面のピクセルごとに 8 〜 32 か所読んでいた (docs/FIX_LIST.md 1-e)。
float MapReachOne(uint2 v, float z, float range, out float w) {
    const float band = mapReach.w;
    const uint top = v.x >> 8;
    w = 1;
    if (top >= 0xffffffu) return 1;
    const float d = top / 16777215.0, past = (z - d) * range;
    if (past <= -band) return 1;
    if (past < band) return (v.x & 255u) / 255.0;
    const float pastDeep = past - (v.y >> 16) * 0.01;
    if (pastDeep >= band) return (v.y >> 8 & 255u) / 255.0;  // (まわりのどの形よりも後ろ: 開いているのは何も無い所だけ)
    w = abs(pastDeep) < band ? 1 : 0.01;  // (形と形の間: ほかのテクセルに合う物があればそちら)
    return (v.y & 255u) / 255.0;
}
float MapReach(int k, float4 p) {
    if (mapReach.z < 0.5) return -1;
    const float2 uv = p.xy * float2(0.5, -0.5) + 0.5;
    if (uv.x < 0 || uv.x >= 1 || uv.y < 0 || uv.y >= 1) return 1;  // (地図の外: 何も無い。MapPastAt と同じ)
    const float2 g = uv * mapSize.x - 0.5, b = floor(g), f = g - b;
    const int last = (int)mapSize.x - 1;
    const int2 o = (int2)mapInfo[k].yz, i0 = clamp((int2)b, 0, last) + o, i1 = clamp((int2)b + 1, 0, last) + o;
    const float range = mapInfo[k].w;
    float4 w, r;
    r.x = MapReachOne(directionReach.Load(int3(i0.x, i0.y, 0)), p.z, range, w.x);
    r.y = MapReachOne(directionReach.Load(int3(i1.x, i0.y, 0)), p.z, range, w.y);
    r.z = MapReachOne(directionReach.Load(int3(i0.x, i1.y, 0)), p.z, range, w.z);
    r.w = MapReachOne(directionReach.Load(int3(i1.x, i1.y, 0)), p.z, range, w.w);
    w *= float4((1 - f.x) * (1 - f.y), f.x * (1 - f.y), (1 - f.x) * f.y, f.x * f.y);
    return dot(w, r) / max(dot(w, 1), 1e-6);
}
)";

const char kMemoryCsHlsl[] = R"(
// 向きの地図のタイル 1 枚の覚えを進める (RenderFrame::mapMemory。kDirectionMapHlsl の directionMemory・MapKeptAt)。
// テクセル (向きに沿った 1 本の線) ごとに、一番下の面の深度と、その面に届いた割合を持つ:
// - 覆う物が無い: 増える。上に物がある: 減る
// - 面が急に深くなった (動くと知らされていない物がどいた): 新しい面は 0 から
// - 面が急に手前になった (そういう物がかぶさった): 前の面を覚えたまま、覆われたとして減らす
// - 初めて見る所: 今の地図のとおり (覆われていなければ 1)
cbuffer MapMemory : register(b0) {
    int4 memAt;     // MapMemoryConstants
    int4 memFrom;
    float4 memStep;
    float4 memSame;
};
Texture2D<float> memDepth : register(t0);
Texture2D<float> memLayer : register(t1);  // 動かない物だけの深度
Texture2D<uint2> memBefore : register(t2);
RWTexture2D<uint2> memOut : register(u0);
[numthreads(8, 8, 1)]
void MemoryCS(uint3 id : SV_DispatchThreadID) {
    const int2 t = (int2)id.xy;
    if (t.x >= memFrom.z || t.y >= memFrom.z) return;
    const float d = memDepth.Load(int3(memAt.xy + t, 0));
    const float base = memSame.y > 0.5 ? memLayer.Load(int3(memAt.xy + t, 0)) : d;
    bool open = d >= base - memSame.z;
    float ground = base, held = open ? 1 : 0;
    const int2 q = t + memFrom.xy;
    const uint2 was = memFrom.w != 0 && all(q >= 0) && all(q < memFrom.z) ? memBefore.Load(int3(memAt.zw + q, 0)) : uint2(0, 0);
    if (was.x != 0 && (was.y >> 12) != 0xfffffu) {
        const float g = (was.y >> 12) / 1048575.0 + memStep.w;
        held = (was.y & 4095u) / 4095.0;
        if (base > g + memSame.x) {
            held = 0;
        } else if (base < g - memSame.x) {
            ground = g;
            open = false;
        }
        held += (open ? memStep.x : -memStep.y) - held * memStep.z;
    }
    memOut[memAt.xy + t] = uint2(max(asuint(d), 1u), (uint)(saturate(ground) * 1048575.0 + 0.5) << 12 | (uint)(saturate(held) * 4095.0 + 0.5));
}
)";

const char kReachCsHlsl[] = R"(
// 向きの地図のタイル 1 枚の各テクセルの「まわりが開いている割合」(RenderFrame::mapReach。kDirectionMapHlsl の MapReach が読む)。
// まわり bake.x テクセルの渦巻き上の 32 か所 (真ん中を重く) のうち、ある面の上の点より手前に形が無い所の割合を、2 つの面で:
// - そのテクセルの形の上 (屋根の上・地面): その形の傾き (まわりの深度から) の面。天候の WetOpen が渦巻きを面に沿わせるのと同じ
//   (地図の面に置くと、斜めに降るとき平らな地面の手前の側が「覆う物」になる)
// - 32 か所で一番奥の高さ (屋根や球の下の地面: 縁で 1 m ほどかけて減る): 水平な面。一番奥は、同じ高さ (slope.z) の所が 3 か所
//   以上ある中で (斜めに見える丸い物の縁は地図で大きく奥にずれる: その 1、2 か所に引かれない)
// と、形が何も無い所の割合 (どの形よりも後ろの点)。渦巻きはテクセルごとに回す (回し方はワールドのテクセルの番号から: 地図が段で
// 動いても同じ所は同じ)。地図の外は開いている (MapPastAt と同じ)。地図は斜めに見える面ほど奥に描いてある (斜面のずらし: 影と
// 同じラスタライザー)。そのテクセルの形の上は、傾きで戻した所とする。
cbuffer ReachBake : register(b0) {
    float4 bake;   // ReachBakeConstants
    int4 tile;
    float4 slope;
    float4 flat;
};
Texture2D<float> reachDepth : register(t0);
RWTexture2D<uint2> reachOut : register(u0);

float ReachDepthAt(int2 q) {
    if (any(q < 0) || any(q >= (int)bake.w)) return 1;
    return reachDepth.Load(int3(tile.xy + q, 0));
}
// 両隣への深度の差のうち小さい方 (段の縁で傾きを大きく見ない。隣に何も無い: 反対側)。
float ReachSlope(float before, float here, float after) {
    const float a = here - before, b = after - here;
    return abs(a) < abs(b) ? a : b;
}
float ReachTurn(int2 c) {
    uint h = (uint)c.x * 73856093u ^ (uint)c.y * 19349663u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return (h & 0xffffu) / 65536.0 * 6.2831853;
}
// 深度 `d0` の点から見た、深度 `d` の形の所が開いているか。
float ReachOpen(float d0, float d) { return d >= 1 ? 1 : saturate((bake.y - (d0 - d) * bake.z) / bake.y); }
[numthreads(8, 8, 1)]
void ReachCS(uint3 id : SV_DispatchThreadID) {
    const int2 t = (int2)id.xy;
    if (t.x >= (int)bake.w || t.y >= (int)bake.w) return;
    const float raw = reachDepth.Load(int3(tile.xy + t, 0));
    if (raw >= 1) {
        reachOut[tile.xy + t] = uint2(0xffffffffu, 0xffffffffu);
        return;
    }
    const float2 g = clamp(float2(ReachSlope(ReachDepthAt(t - int2(1, 0)), raw, ReachDepthAt(t + int2(1, 0))),
                                  ReachSlope(ReachDepthAt(t - int2(0, 1)), raw, ReachDepthAt(t + int2(0, 1)))), -slope.y, slope.y);
    const float d0 = max(raw - min(slope.x * max(abs(g.x), abs(g.y)), slope.y), 0);
    const float turn = ReachTurn(tile.zw + int2(t.x, -t.y));
    const float2 spin = float2(cos(turn), sin(turn));
    float depth[32], weight[32], lift[32], level[32];
    [unroll] for (int i = 0; i < 32; ++i) {
        const float r = bake.x * sqrt((i + 0.5) / 32.0);
        const float a = i * 2.3999632;  // (黄金角: 円盤に均等に)
        const float2 u = float2(cos(a), sin(a));
        const int2 o = (int2)round(float2(u.x * spin.x - u.y * spin.y, u.x * spin.y + u.y * spin.x) * r);
        weight[i] = 1.05 - r / bake.x;
        depth[i] = ReachDepthAt(t + o);
        lift[i] = dot(g, (float2)o);        // (形の面の上で、そこまでの深度の差)
        level[i] = dot(flat.xy, (float2)o);  // (水平な面の上で)
    }
    float deep = d0;
    [unroll] for (int k = 0; k < 32; ++k) {
        int near = 0;
        [unroll] for (int m = 0; m < 32; ++m) near += abs((depth[k] - level[k]) - (depth[m] - level[m])) < slope.z;
        if (depth[k] < 1 && near >= 3) deep = max(deep, depth[k] - level[k]);
    }
    float top = 0, low = 0, none = 0, total = 0;
    [unroll] for (int j = 0; j < 32; ++j) {
        top += ReachOpen(d0 + lift[j], depth[j]) * weight[j];
        low += ReachOpen(deep + level[j], depth[j]) * weight[j];
        none += (depth[j] >= 1) * weight[j];
        total += weight[j];
    }
    const uint below = (uint)min(max(deep - d0, 0) * bake.z * 100 + 0.5, 65535.0);
    reachOut[tile.xy + t] = uint2((uint)(saturate(d0) * 16777215.0) << 8 | (uint)(top / total * 255 + 0.5),
                                  below << 16 | (uint)(none / total * 255 + 0.5) << 8 | (uint)(low / total * 255 + 0.5));
}
)";

const char kSurfaceHlsl[] = R"(
// プラグインが全部の面に加える手 (RenderFrame::surface)。光を当てる前に働く。そのコードが
//   void Surface(inout float3 albedo, inout float rough, float metal, float3 wpos, float3 n, float3 ppos, float3 pn)
// を定義する
// (albedo: 線形、rough 0.04 .. 1、wpos: ワールドでの位置、n: 面の法線 (形から。ワールド)、ppos: 物に付いた
// 模様の場所 (メートル。物の空間の休みの姿勢の位置 x 物の大きさ: 物が動いても回っても変わらない。地形: wpos)、
// pn: その空間での法線 (長さ 1 とは限らない。地形: n))
// し、数値はここから読む。SunShadow(wpos, n)・MapPast(k, w)・shadowInfo が使える。影や地図のような物の外の
// ものは wpos と n で、面に付いた模様 (点・まだら) は ppos と pn で決めると、動く物の上で模様が滑らない。
cbuffer SurfaceData : register(b5) {
    float4 surfaceData[16];
};
// 面の手の絵 (SurfaceTouch::texture。無いとき: 何も結ばれていない - Load は 0)。
Texture2D<float4> surfaceMap : register(t10);
)";

std::string RendererShaderText(std::string_view surface, std::string_view material) {
    // (C++ と同じ数: Renderer3D.h・Toon.h の 1 か所から)
    std::string text = std::format("static const uint kSurfaceFloat4s = {};\nstatic const float kDirectLightScale = {};\n", kSurfaceFloat4s, kDirectLightScale);
    text += std::string(kColorHlsl) + kToonHlsl + kShadersFirst + kDirectionMapHlsl + kSurfaceHlsl;
    text += surface.empty() ? std::string_view(kNoSurface) : surface;
    text += "\n";
    text += material.empty() ? std::string_view(kNoMaterial) : material;
    text += "\n";
    text += kReflectionHlsl;
    text += kShadersLast;
    text += kOutlineHlsl;
    text += kTerrainHlsl;
    text += kPatchHlsl;
    text += kVelocityHlsl;
    return text;
}

}  // namespace rm::space3d
