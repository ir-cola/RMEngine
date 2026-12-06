#include "rm_engine/space3d/runtime/AmbientOcclusion.h"

#include "rm_engine/space3d/runtime/PostMath.h"
#include "rm_engine/space3d/runtime/View.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>

namespace rm::space3d {

namespace {

constexpr char kAoHlsl[] = R"(
cbuffer Ao : register(b0) {
    float4x4 aoProj;     // 目 -> クリップ
    float4x4 aoInvProj;  // クリップ -> 目
    float4 aoInfo;       // x: 半径 (ワールド)、y: 強さ (累乗)、zw: 深度の絵の大きさ (ピクセル)
    float4 aoStep;       // ぼかし: xy 読む向き (AO の絵の 1 ピクセル)、zw: AO の絵の大きさ
};
Texture2D<float> depthMap : register(t0);  // 1 サンプルの深度 (場面と同じ大きさ)
Texture2D<float4> aoFrom : register(t1);   // ぼかす元 (r: AO、g: 距離)

static const int kTaps = 12;

struct FullOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
FullOut FullVS(uint id : SV_VertexID) {
    FullOut o;
    float2 p = float2((id << 1) & 2, id & 2);
    o.uv = p;
    o.pos = float4(p * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}

// 深度の絵のピクセル p (整数) の、目から見た場所。
float3 ViewAt(int2 p) {
    p = clamp(p, int2(0, 0), int2(aoInfo.zw) - 1);
    float d = depthMap.Load(int3(p, 0));
    float2 uv = (p + 0.5) / aoInfo.zw;
    float4 v = mul(aoInvProj, float4(uv.x * 2 - 1, 1 - uv.y * 2, d, 1));
    return v.xyz / v.w;
}

float4 AoPS(FullOut i) : SV_Target {
    int2 q = int2(i.pos.xy);
    int2 p = min(q * 2, int2(aoInfo.zw) - 1);
    float depth = depthMap.Load(int3(p, 0));
    if (depth >= 1) return float4(1, 1e6, 0, 0);  // 何も無い (空)
    float3 c = ViewAt(p);
    // 向き: 隣との差のうち、段差の少ない側 (物のふちで向こうの面を混ぜない)。
    float3 r = ViewAt(p + int2(1, 0)) - c, l = c - ViewAt(p - int2(1, 0));
    float3 u = ViewAt(p + int2(0, 1)) - c, d = c - ViewAt(p - int2(0, 1));
    float3 dx = abs(r.z) < abs(l.z) ? r : l;
    float3 dy = abs(u.z) < abs(d.z) ? u : d;
    float3 n = normalize(cross(dx, dy));
    if (dot(n, -c) < 0) n = -n;  // 目の側へ向ける
    // 半径を画面のピクセルへ。
    float radius = aoInfo.x;
    float4 a = mul(aoProj, float4(c, 1)), b = mul(aoProj, float4(c + float3(radius, 0, 0), 1));
    float pixels = clamp(abs(b.x / b.w - a.x / a.w) * 0.5 * aoInfo.z, 2, aoInfo.w * 0.25);
    // 点ごとに回す (Interleaved Gradient Noise): ぼかしで消える細かいむらになる。
    float turn = 6.2831853 * frac(52.9829189 * frac(dot(float2(q), float2(0.06711056, 0.00583715))));
    float dist = length(c);
    float bias = 0.002 * dist;
    float sum = 0;
    [unroll] for (int k = 0; k < kTaps; ++k) {
        float t = (k + 0.5) / kTaps;
        float angle = k * 2.3999632 + turn;  // 黄金角でらせんに並べる
        float2 o = float2(cos(angle), sin(angle)) * (pixels * t);
        float3 v = ViewAt(p + int2(round(o))) - c;
        float vv = dot(v, v);
        float fade = saturate(1 - vv / (radius * radius));  // 半径より遠い物は数えない
        sum += max(0, dot(v, n) - bias) / (vv + 0.0001 * radius * radius) * fade;
    }
    float open = saturate(1 - 2 * radius * sum / kTaps);
    return float4(pow(open, max(aoInfo.y, 0)), dist, 0, 0);
}

// 7 か所のぼかし (aoStep.xy の向き)。距離が近い (同じ面の) ものだけを混ぜる。
float4 AoBlurPS(FullOut i) : SV_Target {
    int2 q = int2(i.pos.xy);
    float4 center = aoFrom.Load(int3(q, 0));
    if (center.g >= 1e5) return center;
    const float weight[4] = {0.3, 0.22, 0.12, 0.05};
    float sum = center.r * weight[0], total = weight[0];
    [unroll] for (int k = 1; k <= 3; ++k) {
        [unroll] for (int s = -1; s <= 1; s += 2) {
            int2 at = clamp(q + int2(aoStep.xy) * k * s, int2(0, 0), int2(aoStep.zw) - 1);
            float4 v = aoFrom.Load(int3(at, 0));
            float w = weight[k] * saturate(1 - abs(v.g - center.g) / (0.05 * center.g + 0.01));
            sum += v.r * w;
            total += w;
        }
    }
    return float4(sum / total, center.g, 0, 0);
}
)";

struct AoConstants {
    float proj[16];
    float invProj[16];
    float info[4];
    float step[4];
};
static_assert(sizeof(AoConstants) % 16 == 0);

}  // namespace

std::string AoShaderText() { return kAoHlsl; }

bool AmbientOcclusion::EnsurePrograms(ID3D11Device* device, std::string* error) {
    if (vs_ && aoPs_ && blurPs_ && constants_) return true;
    if (failed_) {
        if (error) *error = "AO のシェーダーを作れません";
        return false;
    }
    const std::string text = AoShaderText();
    auto compile = [&](const char* entry, const char* target, Ptr<ID3DBlob>& out) {
        Ptr<ID3DBlob> messages;
        const HRESULT hr = D3DCompile(text.data(), text.size(), "ao", nullptr, nullptr, entry, target, D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                                      &out, &messages);
        if (FAILED(hr) && error) {
            *error = std::format("AO のシェーダー {} をコンパイルできませんでした (0x{:08X})", entry, static_cast<uint32_t>(hr));
            if (messages) *error += std::string(": ") + static_cast<const char*>(messages->GetBufferPointer());
        }
        return SUCCEEDED(hr);
    };
    Ptr<ID3DBlob> code;
    bool ok = compile("FullVS", "vs_4_0", code) && SUCCEEDED(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &vs_));
    ok = ok && compile("AoPS", "ps_4_0", code) && SUCCEEDED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &aoPs_));
    ok = ok && compile("AoBlurPS", "ps_4_0", code) && SUCCEEDED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &blurPs_));
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(AoConstants);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ok = ok && SUCCEEDED(device->CreateBuffer(&bd, nullptr, &constants_));
    if (!ok) {
        failed_ = true;
        vs_.Reset();
        aoPs_.Reset();
        blurPs_.Reset();
        constants_.Reset();
        if (error && error->empty()) *error = "AO のシェーダーを作れませんでした";
    }
    return ok;
}

bool AmbientOcclusion::BeginDepth(ID3D11Device* device, ID3D11DeviceContext* ctx, uint32_t width, uint32_t height, std::string* error) {
    if (!device || !ctx || width == 0 || height == 0) return false;
    if (device != device_) {
        *this = AmbientOcclusion{};
        device_ = device;
    }
    if (!EnsurePrograms(device, error)) return false;
    if (!depth_ || width != width_ || height != height_) {
        depth_.Reset();
        depthTarget_.Reset();
        depthView_.Reset();
        for (int k = 0; k < 2; ++k) {
            ao_[k].Reset();
            aoTarget_[k].Reset();
            aoView_[k].Reset();
        }
        width_ = height_ = 0;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = width;
        td.Height = height;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R32_TYPELESS;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
        D3D11_DEPTH_STENCIL_VIEW_DESC dv{};
        dv.Format = DXGI_FORMAT_D32_FLOAT;
        dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.Format = DXGI_FORMAT_R32_FLOAT;
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MipLevels = 1;
        bool ok = SUCCEEDED(device->CreateTexture2D(&td, nullptr, &depth_)) && SUCCEEDED(device->CreateDepthStencilView(depth_.Get(), &dv, &depthTarget_)) &&
                  SUCCEEDED(device->CreateShaderResourceView(depth_.Get(), &sv, &depthView_));
        td.Width = AoSize(width);
        td.Height = AoSize(height);
        td.Format = DXGI_FORMAT_R16G16_FLOAT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        for (int k = 0; k < 2 && ok; ++k) {
            ok = SUCCEEDED(device->CreateTexture2D(&td, nullptr, &ao_[k])) && SUCCEEDED(device->CreateRenderTargetView(ao_[k].Get(), nullptr, &aoTarget_[k])) &&
                 SUCCEEDED(device->CreateShaderResourceView(ao_[k].Get(), nullptr, &aoView_[k]));
        }
        if (!ok) {
            depth_.Reset();
            if (error) *error = "AO の絵を作れませんでした";
            return false;
        }
        width_ = width;
        height_ = height;
        aoWidth_ = td.Width;
        aoHeight_ = td.Height;
    }
    ctx->OMSetRenderTargets(0, nullptr, depthTarget_.Get());
    ctx->ClearDepthStencilView(depthTarget_.Get(), D3D11_CLEAR_DEPTH, 1.f, 0);
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
    ctx->RSSetViewports(1, &vp);
    return true;
}

ID3D11ShaderResourceView* AmbientOcclusion::Compute(ID3D11Device* device, ID3D11DeviceContext* ctx, const Input& in, std::string* error) {
    if (device != device_ || !depth_ || !vs_) {
        if (error) *error = "AO の深度が描かれていません";
        return nullptr;
    }
    const auto inverse = Inverse(in.projection);
    if (!inverse) {
        if (error) *error = "射影の行列が逆にできません";
        return nullptr;
    }
    AoConstants k{};
    std::memcpy(k.proj, &in.projection.m[0][0], sizeof(k.proj));
    std::memcpy(k.invProj, &inverse->m[0][0], sizeof(k.invProj));
    k.info[0] = std::isfinite(in.radius) && in.radius > 0.001f ? in.radius : 0.5f;
    k.info[1] = std::isfinite(in.intensity) ? std::max(in.intensity, 0.f) : 1.f;
    k.info[2] = static_cast<float>(width_);
    k.info[3] = static_cast<float>(height_);
    k.step[2] = static_cast<float>(aoWidth_);
    k.step[3] = static_cast<float>(aoHeight_);

    ID3D11Buffer* cb = constants_.Get();
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, &cb);
    ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    ctx->OMSetDepthStencilState(nullptr, 0);
    ctx->RSSetState(nullptr);
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(aoWidth_), static_cast<float>(aoHeight_), 0, 1};
    ctx->RSSetViewports(1, &vp);
    ID3D11ShaderResourceView* none[2] = {};
    auto pass = [&](ID3D11PixelShader* ps, int into, ID3D11ShaderResourceView* depth, ID3D11ShaderResourceView* from, float stepX, float stepY) {
        k.step[0] = stepX;
        k.step[1] = stepY;
        ctx->UpdateSubresource(constants_.Get(), 0, nullptr, &k, 0, 0);
        ID3D11RenderTargetView* target = aoTarget_[into].Get();
        ctx->OMSetRenderTargets(1, &target, nullptr);
        ID3D11ShaderResourceView* views[2] = {depth, from};
        ctx->PSSetShaderResources(0, 2, views);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->Draw(3, 0);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->PSSetShaderResources(0, 2, none);
    };
    pass(aoPs_.Get(), 0, depthView_.Get(), nullptr, 0, 0);       // (描き先を外してから深度を読む)
    pass(blurPs_.Get(), 1, nullptr, aoView_[0].Get(), 1, 0);    // 横
    pass(blurPs_.Get(), 0, nullptr, aoView_[1].Get(), 0, 1);    // 縦
    return aoView_[0].Get();
}

}  // namespace rm::space3d
