// 映り込み (環境マップ): Reflections.h を見ること。

#include "rm_engine/space3d/runtime/Reflections.h"

#include "base/Log.h"
#include "rm_engine/space3d/runtime/View.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <mutex>
#include <unordered_map>

namespace rm::space3d {

uint32_t CubeLevels(uint32_t size) {
    uint32_t levels = 1;
    for (uint32_t s = size; s > kCubeSmallest; s /= 2) ++levels;
    return levels;
}

float RoughnessLevel(float rough, uint32_t levels) {
    if (levels <= 1 || !std::isfinite(rough)) return 0;
    return std::clamp(rough, 0.f, 1.f) * static_cast<float>(levels - 1);
}

float LevelRoughness(uint32_t level, uint32_t levels) {
    if (levels <= 1) return 0;
    return std::min(1.f, static_cast<float>(level) / static_cast<float>(levels - 1));
}

float BoxDistance(Vec3 p, Vec3 center, Vec3 half) {
    const float dx = std::max(std::fabs(p.x - center.x) - half.x, 0.f), dy = std::max(std::fabs(p.y - center.y) - half.y, 0.f),
                dz = std::max(std::fabs(p.z - center.z) - half.z, 0.f);
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

std::vector<size_t> ChooseProbes(std::span<const ProbeDraw> probes, Vec3 eye, size_t max) {
    std::vector<size_t> order(probes.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    auto half = [&](size_t i) { return probes[i].size * 0.5f; };
    auto distance = [&](size_t i) { return BoxDistance(eye, probes[i].position, half(i)); };
    auto volume = [&](size_t i) { return std::fabs(probes[i].size.x * probes[i].size.y * probes[i].size.z); };
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return distance(a) < distance(b); });
    if (order.size() > max) order.resize(max);
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        if (probes[a].importance != probes[b].importance) return probes[a].importance > probes[b].importance;
        return volume(a) < volume(b);
    });
    return order;
}

namespace {

// 面ごとの前と上 (Direct3D のキューブマップの順。+Y の面は上が -Z、-Y の面は上が +Z)。
struct FaceAxes {
    Vec3 forward, up;
};
constexpr FaceAxes kFaces[kCubeFaces] = {
    {{1, 0, 0}, {0, 1, 0}}, {{-1, 0, 0}, {0, 1, 0}}, {{0, 1, 0}, {0, 0, -1}},
    {{0, -1, 0}, {0, 0, 1}}, {{0, 0, 1}, {0, 1, 0}}, {{0, 0, -1}, {0, 1, 0}},
};

}  // namespace

Mat4 CubeFaceView(int face, Vec3 at) {
    const FaceAxes& a = kFaces[std::clamp(face, 0, kCubeFaces - 1)];
    return LookAt(at, at + a.forward, a.up);
}

Mat4 CubeFaceProjection(float nearZ, float farZ) { return Perspective(90.f, 1.f, nearZ, farZ); }

Vec3 CubeTexelDirection(int face, float u, float v) {
    const float s = 2 * u - 1, t = 2 * v - 1;
    Vec3 d;
    switch (face) {
        case 0: d = {1, -t, -s}; break;
        case 1: d = {-1, -t, s}; break;
        case 2: d = {s, 1, t}; break;
        case 3: d = {s, -1, -t}; break;
        case 4: d = {s, -t, 1}; break;
        default: d = {-s, -t, -1}; break;
    }
    return Normalize(d);
}

Vec2 EnvBrdf(float rough, float nv) {
    // r = rough * c0 + c1 (Karis 2014、「Physically Based Shading on Mobile」)。
    const float r0 = rough * -1 + 1, r1 = rough * -0.0275f + 0.0425f, r2 = rough * -0.572f + 1.04f, r3 = rough * 0.022f - 0.04f;
    const float a004 = std::min(r0 * r0, std::exp2(-9.28f * std::clamp(nv, 0.f, 1.f))) * r0 + r1;
    return {std::max(a004 * -1.04f + r2, 0.f), std::max(a004 * 1.04f + r3, 0.f)};  // (ざらざらで y がわずかに負になる: 0 で止める)
}

float ProbeWeight(Vec3 p, Vec3 center, Vec3 half, float blend) {
    const float dx = half.x - std::fabs(p.x - center.x), dy = half.y - std::fabs(p.y - center.y), dz = half.z - std::fabs(p.z - center.z);
    const float inside = std::min({dx, dy, dz});
    if (inside <= 0) return 0;
    if (!(blend > 0)) return 1;
    return std::clamp(inside / blend, 0.f, 1.f);
}

Vec3 BoxProject(Vec3 p, Vec3 dir, Vec3 center, Vec3 half, Vec3 capture) {
    const Vec3 lo = center - half, hi = center + half;
    if (p.x < lo.x || p.y < lo.y || p.z < lo.z || p.x > hi.x || p.y > hi.y || p.z > hi.z) return dir;
    // 各軸で、向きの先にある壁までの距離 (向きが 0 の軸は無限)。一番近いもの。
    auto along = [](float d, float from, float l, float h) {
        if (std::fabs(d) < 1e-8f) return 1e30f;
        return ((d > 0 ? h : l) - from) / d;
    };
    const float t = std::min({along(dir.x, p.x, lo.x, hi.x), along(dir.y, p.y, lo.y, hi.y), along(dir.z, p.z, lo.z, hi.z)});
    return (p + dir * t) - capture;
}

// 同じ式を GPU に (上の関数と同じ形に保つ)。
const char kReflectionHlsl[] = R"(
// 映り込み (Reflections.h)。空の環境マップ (t56) と、近くの反射プローブ (t57..t64)。cbuffer Reflections (b10)。
cbuffer Reflections : register(b10) {
    float4 reflectInfo;          // x: プローブの数、y: 空の段の数 - 1、z: 1 = 空の環境マップがある
    float4 probeCenter[8];       // xyz: 箱の真ん中、w: ぼかしの幅
    float4 probeHalf[8];         // xyz: 箱の半分の大きさ、w: 1 = 箱の補正
    float4 probeCapture[8];      // xyz: 撮った点、w: 強さ
    float4 probeLevels[8];       // x: 段の数 - 1
};
TextureCube skyEnvironment : register(t56);
TextureCube probeMaps[8] : register(t57);
SamplerState environmentSampler : register(s5);

float2 EnvBrdf(float rough, float nv) {
    const float4 r = rough * float4(-1, -0.0275, -0.572, 0.022) + float4(1, 0.0425, 1.04, -0.04);
    const float a004 = min(r.x * r.x, exp2(-9.28 * saturate(nv))) * r.x + r.y;
    return max(float2(-1.04, 1.04) * a004 + r.zw, 0);  // (ざらざらで y がわずかに負になる: 0 で止める)
}
float ProbeWeight(float3 p, float3 center, float3 half, float blend) {
    const float3 d = half - abs(p - center);
    const float inside = min(d.x, min(d.y, d.z));
    if (inside <= 0) return 0;
    return blend > 0 ? saturate(inside / blend) : 1;
}
float3 BoxProject(float3 p, float3 dir, float3 center, float3 half, float3 capture) {
    const float3 lo = center - half, hi = center + half;
    if (any(p < lo) || any(p > hi)) return dir;
    const float3 wall = dir > 0 ? hi : lo;
    const float3 t3 = abs(dir) < 1e-8 ? 1e30 : (wall - p) / dir;
    const float t = min(t3.x, min(t3.y, t3.z));
    return p + dir * t - capture;
}
// 面から目へ映る光 (線形): 映った向きを粗さの段で読み (近くのプローブを前から重ね、残りは空)、環境の BRDF を掛ける。
float3 Reflection(float3 wpos, float3 n, float3 v, float rough, float3 f0) {
    const float3 r = reflect(-v, n);
    float3 c = 0;
    float left = 1;
    int used = 0;
    const int count = (int)reflectInfo.x;
    [branch] if (count > 0) {  // (プローブが無い場面: 8 回の分かれ道ごと飛ばす)
        [unroll] for (int k = 0; k < 8; ++k) {
            [branch] if (k < count && used < 2 && left > 0.002) {
                const float w = ProbeWeight(wpos, probeCenter[k].xyz, probeHalf[k].xyz, probeCenter[k].w);
                [branch] if (w > 0) {
                    const float3 d = probeHalf[k].w > 0.5 ? BoxProject(wpos, r, probeCenter[k].xyz, probeHalf[k].xyz, probeCapture[k].xyz) : r;
                    c += probeMaps[k].SampleLevel(environmentSampler, d, rough * probeLevels[k].x).rgb * (probeCapture[k].w * w * left);
                    left *= 1 - w;
                    ++used;
                }
            }
        }
    }
    // 空 (環境マップが無い: 作れなかった - 環境光の 2 色を映った向きで混ぜる、前の式)。
    const float3 sky = reflectInfo.z > 0.5 ? skyEnvironment.SampleLevel(environmentSampler, r, rough * reflectInfo.y).rgb
                                           : lerp(ambientGround.rgb, ambientSky.rgb, 0.5 + 0.5 * r.y);
    c += sky * left;
    const float2 ab = EnvBrdf(rough, max(dot(n, v), 1e-4));
    return c * (f0 * ab.x + ab.y);
}
)";

const char kEnvironmentHlsl[] = R"(
// 環境マップを作る (Reflections.cpp)。面を覆う三角形 1 つ。faceInvViewProj: その面のクリップ空間 -> ワールドでの向き。
cbuffer Face : register(b0) {
    float4x4 faceInvViewProj;
    float4 faceInfo;   // x: ぼかす粗さ、y: 元の絵の一辺、z: 読む本数
    float4 gradientUp;    // 環境光の 2 色の空: 上
    float4 gradientDown;  // ... 下
};
TextureCube source : register(t0);
SamplerState sourceSampler : register(s0);
static const float PI = 3.14159265;

struct FaceOut { float4 pos : SV_Position; float2 ndc : TEXCOORD0; };
FaceOut FaceVS(uint id : SV_VertexID) {
    FaceOut o;
    float2 p = float2((id << 1) & 2, id & 2);
    o.ndc = p * float2(2, -2) + float2(-1, 1);
    o.pos = float4(o.ndc, 1, 1);
    return o;
}
float3 FaceDir(float2 ndc) {
    const float4 a = mul(faceInvViewProj, float4(ndc, 0, 1));
    const float4 b = mul(faceInvViewProj, float4(ndc, 1, 1));
    return normalize(b.xyz / b.w - a.xyz / a.w);
}
// 空が無いとき: 環境光の上の色と下の色を、向きの Y でなめらかにつなぐ。
float4 GradientPS(FaceOut o) : SV_Target {
    const float3 d = FaceDir(o.ndc);
    return float4(lerp(gradientDown.rgb, gradientUp.rgb, 0.5 + 0.5 * d.y), 1);
}
// Hammersley 列 (ビットを逆に並べた数)。
float RadicalInverse(uint b) {
    b = (b << 16u) | (b >> 16u);
    b = ((b & 0x55555555u) << 1u) | ((b & 0xAAAAAAAAu) >> 1u);
    b = ((b & 0x33333333u) << 2u) | ((b & 0xCCCCCCCCu) >> 2u);
    b = ((b & 0x0F0F0F0Fu) << 4u) | ((b & 0xF0F0F0F0u) >> 4u);
    b = ((b & 0x00FF00FFu) << 8u) | ((b & 0xFF00FF00u) >> 8u);
    return float(b) * 2.3283064365386963e-10;
}
// GGX の微小な面の向き (重要度サンプリング)。a: 粗さの 2 乗 (Shade と同じ)。
float3 GgxHalf(float2 xi, float a, float3 n) {
    const float phi = 2 * PI * xi.x;
    const float cosT = sqrt((1 - xi.y) / (1 + (a * a - 1) * xi.y));
    const float sinT = sqrt(1 - cosT * cosT);
    const float3 up = abs(n.z) < 0.999 ? float3(0, 0, 1) : float3(1, 0, 0);
    const float3 t = normalize(cross(up, n));
    const float3 b = cross(n, t);
    return t * (sinT * cos(phi)) + b * (sinT * sin(phi)) + n * cosT;
}
// 粗さ faceInfo.x で GGX でぼかす (法線 = 視線 = この向き: split-sum の近似)。遠い向きは、サンプル 1 本が覆う広さに合う
// 細かさで読む (filtered importance sampling: 少ない本数でつぶつぶが出ない)。
float4 PrefilterPS(FaceOut o) : SV_Target {
    const float3 n = FaceDir(o.ndc);
    const float rough = faceInfo.x;
    const float a = rough * rough;
    const uint count = (uint)faceInfo.z;
    const float texel = 4 * PI / (6 * faceInfo.y * faceInfo.y);
    float3 sum = 0;
    float weight = 0;
    [loop] for (uint i = 0; i < count; ++i) {
        const float2 xi = float2(float(i) / float(count), RadicalInverse(i));
        const float3 h = GgxHalf(xi, a, n);
        const float nh = saturate(dot(n, h));
        const float3 l = 2 * nh * h - n;
        const float nl = dot(n, l);
        if (nl <= 0) continue;
        const float dd = nh * nh * (a * a - 1) + 1;
        const float D = a * a / (PI * dd * dd);
        const float pdf = D * 0.25;  // (D nh / (4 vh)、v = n なので vh = nh)
        const float solid = 1 / (float(count) * pdf + 1e-4);
        const float lod = 0.5 * log2(max(solid / texel, 1e-6)) + 1;
        sum += source.SampleLevel(sourceSampler, l, max(lod, 0)).rgb * nl;
        weight += nl;
    }
    return float4(weight > 0 ? sum / weight : source.SampleLevel(sourceSampler, n, 0).rgb, 1);
}
)";

// --- GPU ---

struct ReflectionKit {
    template <class T>
    using Ptr = Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11VertexShader> faceVs;
    Ptr<ID3D11PixelShader> gradientPs, prefilterPs;
    Ptr<ID3D11Buffer> faceCb;
    Ptr<ID3D11SamplerState> sampler;  // なめらか・端で止まる・ミップあり (ぼかしと、描くときの s5)
    Ptr<ID3D11DepthStencilState> depthOff;
    Ptr<ID3D11RasterizerState> raster;
};

namespace {

constexpr uint32_t kPrefilterSamples = 64;

struct FaceConstants {
    float invViewProj[16];
    float info[4];
    float up[4];
    float down[4];
};
static_assert(sizeof(FaceConstants) % 16 == 0);

std::shared_ptr<ReflectionKit> MakeKit(ID3D11Device* device, std::string* error) {
    auto kit = std::make_shared<ReflectionKit>();
    const std::string_view text = kEnvironmentHlsl;
    auto compile = [&](const char* entry, const char* target, Microsoft::WRL::ComPtr<ID3DBlob>& out) {
        Microsoft::WRL::ComPtr<ID3DBlob> messages;
        const HRESULT hr = D3DCompile(text.data(), text.size(), "environment", nullptr, nullptr, entry, target,
                                      D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &messages);
        if (FAILED(hr) && error) {
            *error = std::format("映り込みのシェーダー {} をコンパイルできませんでした (0x{:08X})", entry, static_cast<uint32_t>(hr));
            if (messages) *error += std::string(": ") + static_cast<const char*>(messages->GetBufferPointer());
        }
        return SUCCEEDED(hr);
    };
    Microsoft::WRL::ComPtr<ID3DBlob> code;
    bool ok = compile("FaceVS", "vs_4_0", code) && SUCCEEDED(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &kit->faceVs));
    ok = ok && compile("GradientPS", "ps_4_0", code) &&
         SUCCEEDED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &kit->gradientPs));
    ok = ok && compile("PrefilterPS", "ps_4_0", code) &&
         SUCCEEDED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &kit->prefilterPs));
    if (!ok) return nullptr;
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(FaceConstants);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthEnable = FALSE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    if (FAILED(device->CreateBuffer(&bd, nullptr, &kit->faceCb)) || FAILED(device->CreateSamplerState(&sd, &kit->sampler)) ||
        FAILED(device->CreateDepthStencilState(&dd, &kit->depthOff)) || FAILED(device->CreateRasterizerState(&rd, &kit->raster))) {
        if (error) *error = "映り込みの準備 (定数・サンプラー・状態) に失敗しました";
        return nullptr;
    }
    return kit;
}

// デバイスごとに 1 つ (そのデバイスのレンダラーで共有。Renderer3D.cpp の Shared と同じ持ち方)。
std::shared_ptr<ReflectionKit> KitFor(ID3D11Device* device, std::string* error) {
    static std::mutex mutex;
    static std::unordered_map<ID3D11Device*, std::weak_ptr<ReflectionKit>> kits;
    std::lock_guard lock(mutex);
    std::erase_if(kits, [](const auto& kv) { return kv.second.expired(); });
    if (auto found = kits[device].lock()) return found;
    auto made = MakeKit(device, error);
    if (made) {
        kits[device] = made;
    } else {
        kits.erase(device);
    }
    return made;
}

void CopyMatrix(float out[16], const Mat4& m) { std::memcpy(out, &m.m[0][0], sizeof(float) * 16); }

// 面 `face` を目の場所 (0, 0, 0) から見たクリップ空間 -> ワールドの向き。
Mat4 FaceInverse(int face) {
    const auto inv = Inverse(CubeFaceProjection() * CubeFaceView(face, {0, 0, 0}));
    return inv ? *inv : Mat4{};
}

uint64_t Mix(uint64_t h, uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h;
}
uint64_t ColorsPrint(Color up, Color down) {
    uint64_t h = 0x51ED2700ull;
    for (float x : {up.r, up.g, up.b, down.r, down.g, down.b}) {
        uint32_t bits = 0;
        std::memcpy(&bits, &x, 4);
        h = Mix(h, bits);
    }
    return h;
}

}  // namespace

bool EnvironmentCube::Make(ID3D11Device* device, uint32_t edge, std::string* error) {
    *this = EnvironmentCube{};
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = edge;
    td.MipLevels = 0;  // 全部 (GenerateMips: ぼかすときに遠い向きを粗く読む)
    td.ArraySize = kCubeFaces;
    td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    td.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE | D3D11_RESOURCE_MISC_GENERATE_MIPS;
    auto fail = [&](const char* what) {
        if (error) *error = std::format("映り込みの絵 ({}) を GPU に作れません", what);
        *this = EnvironmentCube{};
        return false;
    };
    if (FAILED(device->CreateTexture2D(&td, nullptr, &raw))) return fail("描く絵");
    raw->GetDesc(&td);
    rawLevels = td.MipLevels;
    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
    vd.Format = td.Format;
    vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
    vd.TextureCube.MipLevels = static_cast<UINT>(-1);
    if (FAILED(device->CreateShaderResourceView(raw.Get(), &vd, &rawView))) return fail("描く絵");
    for (int f = 0; f < kCubeFaces; ++f) {
        D3D11_RENDER_TARGET_VIEW_DESC rd{};
        rd.Format = td.Format;
        rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
        rd.Texture2DArray.MipSlice = 0;
        rd.Texture2DArray.FirstArraySlice = static_cast<UINT>(f);
        rd.Texture2DArray.ArraySize = 1;
        if (FAILED(device->CreateRenderTargetView(raw.Get(), &rd, &faces[static_cast<size_t>(f)]))) return fail("描く絵の面");
    }
    levelCount = CubeLevels(edge);
    td.MipLevels = levelCount;
    td.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &filtered))) return fail("ぼかした絵");
    vd.TextureCube.MipLevels = levelCount;
    if (FAILED(device->CreateShaderResourceView(filtered.Get(), &vd, &view))) return fail("ぼかした絵");
    levels.resize(static_cast<size_t>(kCubeFaces) * levelCount);
    for (int f = 0; f < kCubeFaces; ++f) {
        for (uint32_t l = 0; l < levelCount; ++l) {
            D3D11_RENDER_TARGET_VIEW_DESC rd{};
            rd.Format = td.Format;
            rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
            rd.Texture2DArray.MipSlice = l;
            rd.Texture2DArray.FirstArraySlice = static_cast<UINT>(f);
            rd.Texture2DArray.ArraySize = 1;
            if (FAILED(device->CreateRenderTargetView(filtered.Get(), &rd, &levels[static_cast<size_t>(f) * levelCount + l]))) return fail("ぼかした絵の段");
        }
    }
    size = edge;
    return true;
}

bool Reflections::Ready(ID3D11Device* device) {
    if (failed_ || !device) return false;
    if (kit_ && sky_.view && constants_) return true;
    std::string why;
    kit_ = KitFor(device, &why);
    bool ok = kit_ != nullptr;
    if (ok && !sky_.view) ok = sky_.Make(device, kSkyCubeSize, &why);
    if (ok && !constants_) {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(ReflectionConstants);
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        ok = SUCCEEDED(device->CreateBuffer(&bd, nullptr, &constants_));
        if (!ok) why = "映り込みの定数を作れません";
    }
    if (!ok) {
        log::Warn("映り込み (環境マップ) を作れません (空の 2 色だけを映します): {}", why);
        failed_ = true;
        kit_.reset();
        sky_ = EnvironmentCube{};
        constants_.Reset();
    }
    return ok;
}

void Reflections::DrawSkyFace(ID3D11DeviceContext* ctx, const SkyFaceSource* sky, int face) {
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(sky_.size), static_cast<float>(sky_.size), 0, 1};
    ID3D11RenderTargetView* rtv = sky_.faces[static_cast<size_t>(face)].Get();
    ctx->OMSetRenderTargets(1, &rtv, nullptr);
    ctx->RSSetViewports(1, &vp);
    if (sky) {
        SkyConstants k = sky->constants;
        CopyMatrix(k.invViewProj, FaceInverse(face));
        ctx->UpdateSubresource(sky->constantBuffer, 0, nullptr, &k, 0, 0);
        ID3D11Buffer* cb = sky->constantBuffer;
        ctx->PSSetConstantBuffers(3, 1, &cb);
        ctx->PSSetShaderResources(0, static_cast<UINT>(sky->views.size()), sky->views.data());
        ctx->PSSetSamplers(1, 2, sky->samplers.data());
        ctx->VSSetShader(sky->vs, nullptr, 0);
        ctx->PSSetShader(sky->ps, nullptr, 0);
    } else {
        ctx->VSSetShader(kit_->faceVs.Get(), nullptr, 0);
        ctx->PSSetShader(kit_->gradientPs.Get(), nullptr, 0);
        FaceConstants k{};
        CopyMatrix(k.invViewProj, FaceInverse(face));
        std::memcpy(k.up, &gradientUp_, sizeof(k.up));
        std::memcpy(k.down, &gradientDown_, sizeof(k.down));
        ctx->UpdateSubresource(kit_->faceCb.Get(), 0, nullptr, &k, 0, 0);
        ID3D11Buffer* cb = kit_->faceCb.Get();
        ctx->PSSetConstantBuffers(0, 1, &cb);
    }
    ctx->Draw(3, 0);
    ++facesDrawn_;
}

void Reflections::Prepare(ID3D11DeviceContext* ctx) {
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    ctx->OMSetDepthStencilState(kit_->depthOff.Get(), 0);
    ctx->RSSetState(kit_->raster.Get());
    ctx->GSSetShader(nullptr, nullptr, 0);
}

void Reflections::Filter(ID3D11DeviceContext* ctx, EnvironmentCube& cube) {
    Prepare(ctx);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ID3D11ShaderResourceView* none = nullptr;
    ctx->PSSetShaderResources(0, 1, &none);
    ctx->GenerateMips(cube.rawView.Get());
    // 段 0 は鏡: そのまま写す。
    for (int f = 0; f < kCubeFaces; ++f) {
        ctx->CopySubresourceRegion(cube.filtered.Get(), D3D11CalcSubresource(0, static_cast<UINT>(f), cube.levelCount), 0, 0, 0, cube.raw.Get(),
                                   D3D11CalcSubresource(0, static_cast<UINT>(f), cube.rawLevels), nullptr);
    }
    ctx->VSSetShader(kit_->faceVs.Get(), nullptr, 0);
    ctx->PSSetShader(kit_->prefilterPs.Get(), nullptr, 0);
    ID3D11Buffer* cb = kit_->faceCb.Get();
    ctx->PSSetConstantBuffers(0, 1, &cb);
    ID3D11SamplerState* sampler = kit_->sampler.Get();
    ctx->PSSetSamplers(0, 1, &sampler);
    for (uint32_t l = 1; l < cube.levelCount; ++l) {
        const float edge = static_cast<float>(std::max(1u, cube.size >> l));
        const D3D11_VIEWPORT vp{0, 0, edge, edge, 0, 1};
        ctx->RSSetViewports(1, &vp);
        for (int f = 0; f < kCubeFaces; ++f) {
            FaceConstants k{};
            CopyMatrix(k.invViewProj, FaceInverse(f));
            k.info[0] = LevelRoughness(l, cube.levelCount);
            k.info[1] = static_cast<float>(cube.size);
            k.info[2] = static_cast<float>(kPrefilterSamples);
            ctx->UpdateSubresource(kit_->faceCb.Get(), 0, nullptr, &k, 0, 0);
            ID3D11RenderTargetView* rtv = cube.levels[static_cast<size_t>(f) * cube.levelCount + l].Get();
            ctx->OMSetRenderTargets(1, &rtv, nullptr);
            ID3D11ShaderResourceView* src = cube.rawView.Get();
            ctx->PSSetShaderResources(0, 1, &src);
            ctx->Draw(3, 0);
            ctx->PSSetShaderResources(0, 1, &none);
        }
    }
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ID3D11SamplerState* noSampler = nullptr;
    ctx->PSSetSamplers(0, 1, &noSampler);  // (s0 はレンダラーでは影の比べるサンプラー: ここのものを残さない)
    cube.ready = true;
    ++filtered_;
}

void Reflections::UpdateSky(ID3D11Device* device, ID3D11DeviceContext* ctx, const SkyFaceSource* sky, Color up, Color down, bool all) {
    facesDrawn_ = filtered_ = 0;
    if (borrowing_ || !Ready(device)) return;
    const uint64_t print = sky ? Mix(1, sky->fingerprint) : Mix(2, ColorsPrint(up, down));
    if (print != skyPrint_) {
        if (fromSky_ != (sky != nullptr) || !sky) all = true;  // (空と 2 色の空を行き来した・2 色の空は軽い: 全部すぐ)
        skyPrint_ = print;
        fromSky_ = sky != nullptr;
        skyDirty_ = true;
    }
    if (!skyDirty_) return;
    gradientUp_ = up;
    gradientDown_ = down;
    Prepare(ctx);
    if (all || !sky_.ready) {
        for (int f = 0; f < kCubeFaces; ++f) {
            DrawSkyFace(ctx, sky, f);
            facePrints_[static_cast<size_t>(f)] = print;
        }
        sky_.nextFace = 0;
    } else {
        const int f = sky_.nextFace;
        DrawSkyFace(ctx, sky, f);
        facePrints_[static_cast<size_t>(f)] = print;
        sky_.nextFace = (f + 1) % kCubeFaces;
        if (sky_.nextFace != 0) {
            ctx->OMSetRenderTargets(0, nullptr, nullptr);
            if (sky) {
                ID3D11ShaderResourceView* none[kSkyTextures + 1] = {};
                ctx->PSSetShaderResources(0, static_cast<UINT>(std::size(none)), none);
            }
            return;  // (6 面がそろうまで、前のぼかした絵を使う)
        }
    }
    if (sky) {
        ID3D11ShaderResourceView* none[kSkyTextures + 1] = {};
        ctx->PSSetShaderResources(0, static_cast<UINT>(std::size(none)), none);
    }
    Filter(ctx, sky_);
    // 描いている間に空が変わった面があれば、もう一回り。
    skyDirty_ = std::any_of(facePrints_.begin(), facePrints_.end(), [&](uint64_t p) { return p != skyPrint_; });
}

ProbeState* Reflections::Probe(ID3D11Device* device, uint64_t id, uint32_t size) {
    if (!Ready(device)) return nullptr;
    ProbeState& p = probes_[id];
    p.seen = true;
    if (p.cube.size != size || !p.cube.view) {
        p = ProbeState{};
        p.seen = true;
        std::string why;
        if (!p.cube.Make(device, size, &why)) {
            log::Warn("反射プローブの絵を作れません: {}", why);
            probes_.erase(id);
            return nullptr;
        }
    }
    return &p;
}

void Reflections::BeginProbes() {
    for (auto& [id, p] : probes_) p.seen = false;
}

void Reflections::EndProbes() {
    std::erase_if(probes_, [](const auto& kv) { return !kv.second.seen; });
}

void Reflections::CopyFace(ID3D11DeviceContext* ctx, ProbeState& probe, int face, ID3D11Texture2D* from) {
    ctx->CopySubresourceRegion(probe.cube.raw.Get(), D3D11CalcSubresource(0, static_cast<UINT>(face), probe.cube.rawLevels), 0, 0, 0, from, 0, nullptr);
}

void Reflections::SetDrawn(std::span<const ProbeDraw* const> probes, std::span<ID3D11ShaderResourceView* const> views, std::span<const uint32_t> levels) {
    drawn_ = 0;
    drawnViews_ = {};
    for (size_t i = 0; i < probes.size() && i < views.size() && i < levels.size() && drawn_ < static_cast<int>(kMaxProbesDrawn); ++i) {
        const ProbeDraw& p = *probes[i];
        const size_t k = static_cast<size_t>(drawn_++);
        const Vec3 half = p.size * 0.5f;
        frame_.center[k][0] = p.position.x, frame_.center[k][1] = p.position.y, frame_.center[k][2] = p.position.z;
        frame_.center[k][3] = std::max(p.blend, 0.f);
        frame_.half[k][0] = std::fabs(half.x), frame_.half[k][1] = std::fabs(half.y), frame_.half[k][2] = std::fabs(half.z);
        frame_.half[k][3] = p.boxProjection ? 1.f : 0.f;
        frame_.capture[k][0] = p.position.x, frame_.capture[k][1] = p.position.y, frame_.capture[k][2] = p.position.z;
        frame_.capture[k][3] = std::max(p.intensity, 0.f);
        frame_.levels[k][0] = static_cast<float>(levels[i]);
        drawnViews_[k] = views[i];
    }
}

void Reflections::Bind(ID3D11DeviceContext* ctx) {
    if (!constants_ && !borrowing_) return;
    if (!constants_) {  // (借りる側: 自分の定数を作る)
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(ReflectionConstants);
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        ctx->GetDevice(&device);
        if (FAILED(device->CreateBuffer(&bd, nullptr, &constants_))) return;
        if (!kit_) kit_ = KitFor(device.Get(), nullptr);
    }
    ID3D11ShaderResourceView* view = borrowing_ ? borrowed_ : sky_.ready ? sky_.view.Get() : nullptr;
    frame_.info[0] = static_cast<float>(drawn_);
    frame_.info[1] = view ? static_cast<float>((borrowing_ ? borrowedLevels_ : sky_.levelCount) - 1) : 0.f;
    frame_.info[2] = view ? 1.f : 0.f;
    ctx->UpdateSubresource(constants_.Get(), 0, nullptr, &frame_, 0, 0);
    ID3D11Buffer* cb = constants_.Get();
    ctx->PSSetConstantBuffers(kReflectionCbSlot, 1, &cb);
    ctx->PSSetShaderResources(kEnvironmentSlot, 1, &view);
    ctx->PSSetShaderResources(kProbeSlot, static_cast<UINT>(kMaxProbesDrawn), drawnViews_.data());
    ID3D11SamplerState* sampler = kit_ ? kit_->sampler.Get() : nullptr;
    ctx->PSSetSamplers(kReflectionSamplerSlot, 1, &sampler);
}

void Reflections::Unbind(ID3D11DeviceContext* ctx) {
    ID3D11ShaderResourceView* none[1 + kMaxProbesDrawn] = {};
    ctx->PSSetShaderResources(kEnvironmentSlot, static_cast<UINT>(std::size(none)), none);
    ID3D11Buffer* noCb = nullptr;
    ctx->PSSetConstantBuffers(kReflectionCbSlot, 1, &noCb);
}

// ---- 焼いたプローブのファイル (DDS) ----

namespace {

// DDS の見出し (Microsoft の DDS_HEADER と DDS_HEADER_DXT10)。
constexpr uint32_t kDdsMagic = 0x20534444;  // "DDS "
constexpr uint32_t kDx10 = 0x30315844;      // "DX10"
constexpr uint32_t kDxgiRgba16Float = 10;   // DXGI_FORMAT_R16G16B16A16_FLOAT
constexpr uint32_t kDimensionTexture2D = 3;
constexpr uint32_t kMiscTextureCube = 0x4;
constexpr size_t kDdsHeaderBytes = 4 + 124 + 20;
constexpr size_t kPixelBytes = 8;

void Put(std::vector<uint8_t>& out, size_t at, uint32_t v) { std::memcpy(out.data() + at, &v, 4); }
uint32_t Get(std::span<const uint8_t> in, size_t at) {
    uint32_t v = 0;
    std::memcpy(&v, in.data() + at, 4);
    return v;
}

}  // namespace

size_t ProbePixelBytes(uint32_t size, uint32_t levels) {
    size_t face = 0;
    for (uint32_t l = 0; l < levels; ++l) {
        const size_t edge = std::max<size_t>(size >> l, 1);
        face += edge * edge * kPixelBytes;
    }
    return face * kCubeFaces;
}

std::vector<uint8_t> WriteProbeFile(const ProbeFile& probe) {
    std::vector<uint8_t> out(kDdsHeaderBytes, 0);
    Put(out, 0, kDdsMagic);
    Put(out, 4, 124);                                  // dwSize
    Put(out, 8, 0x1 | 0x2 | 0x4 | 0x8 | 0x1000 | 0x20000);  // CAPS | HEIGHT | WIDTH | PITCH | PIXELFORMAT | MIPMAPCOUNT
    Put(out, 12, probe.size);                          // dwHeight
    Put(out, 16, probe.size);                          // dwWidth
    Put(out, 20, probe.size * static_cast<uint32_t>(kPixelBytes));  // dwPitchOrLinearSize
    Put(out, 28, probe.levels);                        // dwMipMapCount
    Put(out, 76, 32);                                  // ddspf.dwSize
    Put(out, 80, 0x4);                                 // ddspf.dwFlags = FOURCC
    Put(out, 84, kDx10);                               // ddspf.dwFourCC
    Put(out, 108, 0x8 | 0x1000 | 0x400000);            // dwCaps = COMPLEX | TEXTURE | MIPMAP
    Put(out, 112, 0x200 | 0xFC00);                     // dwCaps2 = CUBEMAP と 6 面
    Put(out, 128, kDxgiRgba16Float);                   // DXT10: dxgiFormat
    Put(out, 132, kDimensionTexture2D);                // resourceDimension
    Put(out, 136, kMiscTextureCube);                   // miscFlag
    Put(out, 140, 1);                                  // arraySize (キューブ 1 つ = 6 面)
    out.insert(out.end(), probe.pixels.begin(), probe.pixels.end());
    return out;
}

std::optional<ProbeFile> ReadProbeFile(std::span<const uint8_t> bytes, std::string* error) {
    auto fail = [&](const char* why) -> std::optional<ProbeFile> {
        if (error) *error = why;
        return std::nullopt;
    };
    if (bytes.size() < kDdsHeaderBytes || Get(bytes, 0) != kDdsMagic || Get(bytes, 4) != 124) return fail("DDS のファイルではありません");
    if (Get(bytes, 84) != kDx10 || Get(bytes, 128) != kDxgiRgba16Float) return fail("半精度の RGBA (R16G16B16A16_FLOAT) ではありません");
    if ((Get(bytes, 136) & kMiscTextureCube) == 0 || Get(bytes, 140) != 1) return fail("キューブマップ 1 つではありません");
    ProbeFile p;
    p.size = Get(bytes, 16);
    p.levels = std::max<uint32_t>(Get(bytes, 28), 1);
    if (p.size != Get(bytes, 12) || p.size < 1 || p.size > kProbeLargest) return fail("面の大きさが合いません (正方形で 1024 まで)");
    if (p.levels > static_cast<uint32_t>(std::bit_width(p.size))) return fail("段の数が多すぎます");
    const size_t want = ProbePixelBytes(p.size, p.levels);
    if (bytes.size() - kDdsHeaderBytes < want) return fail("途中で切れています");
    p.pixels.assign(bytes.begin() + kDdsHeaderBytes, bytes.begin() + static_cast<std::ptrdiff_t>(kDdsHeaderBytes + want));
    return p;
}

std::optional<ProbeFile> Reflections::ReadProbe(ID3D11DeviceContext* ctx, uint64_t id, std::string* error) {
    const ProbeState* st = FindProbe(id);
    if (!st || !st->cube.ready || !st->cube.filtered) {
        if (error) *error = "まだ撮り終えていません";
        return std::nullopt;
    }
    const EnvironmentCube& cube = st->cube;
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    ctx->GetDevice(&device);
    D3D11_TEXTURE2D_DESC td{};
    cube.filtered->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    td.MiscFlags = 0;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &staging))) {
        if (error) *error = "読み出し用の絵を GPU に作れません";
        return std::nullopt;
    }
    ctx->CopyResource(staging.Get(), cube.filtered.Get());
    ProbeFile p;
    p.size = cube.size;
    p.levels = cube.levelCount;
    p.pixels.resize(ProbePixelBytes(p.size, p.levels));
    size_t at = 0;
    for (UINT face = 0; face < kCubeFaces; ++face) {
        for (UINT level = 0; level < cube.levelCount; ++level) {
            const UINT sub = D3D11CalcSubresource(level, face, cube.levelCount);
            D3D11_MAPPED_SUBRESOURCE m{};
            if (FAILED(ctx->Map(staging.Get(), sub, D3D11_MAP_READ, 0, &m))) {
                if (error) *error = "GPU の絵を読めません";
                return std::nullopt;
            }
            const size_t edge = std::max<size_t>(cube.size >> level, 1);
            const size_t row = edge * kPixelBytes;
            for (size_t y = 0; y < edge; ++y) {
                std::memcpy(p.pixels.data() + at, static_cast<const uint8_t*>(m.pData) + y * m.RowPitch, row);
                at += row;
            }
            ctx->Unmap(staging.Get(), sub);
        }
    }
    return p;
}

}  // namespace rm::space3d
