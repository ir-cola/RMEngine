// 絵の仕上げ: PostEffects.h を見ること。式は PostMath.h (CPU の同じもの) と合わせる。

#include "rm_engine/space3d/runtime/PostEffects.h"

#include "base/Log.h"
#include "rm_engine/space3d/runtime/SkyShader.h"

#include <d3dcompiler.h>

#include <cmath>
#include <format>
#include <map>
#include <mutex>
#include <utility>

namespace rm::space3d {

namespace {

// (kColorHlsl の ToScreen / ToLinear の後に置く。SAMPLES はテキストの頭で決める)
constexpr char kPostHlsl[] = R"(
cbuffer Post : register(b0) {
    float4 postTone;   // x: トーンマップ (0 なし、1 ニュートラル、2 ACES)、y: 手で決めた明るさの倍率 (2^EV)、z: 1 = 自動露出の EV を掛ける
    float4 postAuto;   // x: dt (秒)、y: 最小の EV、z: 最大の EV、w: 1 = 前の EV が無い (すぐ合わせる)
    float4 postAuto2;  // x: 暗さに慣れる速さ、y: まぶしさに慣れる速さ、z: 明るさの絵の最後のミップ、w: 明るさの絵の 1 テクセル (uv)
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

float4 FinishPS(FullOut i) : SV_Target {
    float scale = postTone.y;
    if (postTone.z > 0.5) scale *= exp2(evNow.Load(int3(0, 0, 0)));
    int2 p = int2(i.pos.xy);
    float4 sum = 0;
#if SAMPLES > 1
    [unroll] for (int s = 0; s < SAMPLES; ++s) {
        float4 c = hdr.Load(p, s);
        sum += float4(ToneMap(c.rgb * scale, postTone.x), c.a);
    }
    sum /= SAMPLES;
#else
    float4 c = hdr.Load(int3(p, 0));
    sum = float4(ToneMap(c.rgb * scale, postTone.x), c.a);
#endif
    return float4(ToScreen(sum.rgb), saturate(sum.a));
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

struct PostConstants {
    float tone[4];
    float autoA[4];
    float autoB[4];
};
static_assert(sizeof(PostConstants) % 16 == 0);

constexpr uint32_t kLumSize = 128;
constexpr uint32_t kLumLevels = 8;  // 128 .. 1

}  // namespace

std::string PostShaderText(unsigned samples) {
    return std::format("#define SAMPLES {}\n", samples > 1 ? samples : 1) + kColorHlsl + kPostHlsl;
}

struct PostEffects::Programs {
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> finish, lum, adapt;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler;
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
    const std::pair<const char*, Microsoft::WRL::ComPtr<ID3D11PixelShader>*> pixel[] = {{"FinishPS", &p->finish}, {"LumPS", &p->lum}, {"AdaptPS", &p->adapt}};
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
    if (FAILED(device->CreateBuffer(&bd, nullptr, &p->constants)) || FAILED(device->CreateSamplerState(&sd, &p->sampler))) {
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
    if (!programs_) {
        programs_ = ProgramsFor(device, in.samples, error);
        if (!programs_) return false;
    }
    const bool wantAuto = in.settings && in.settings->autoExposure;
    if (!wantAuto) return true;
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

bool PostEffects::Run(ID3D11Device* device, ID3D11DeviceContext* ctx, const Input& in, std::string* error) {
    if (!device || !ctx || !in.hdr || !in.hdrView || !in.target || in.width == 0 || in.height == 0) return false;
    if (!Ensure(device, in, error)) return false;
    const PostSettings none{.tone = ToneCurve::None};
    const PostSettings& s = in.settings ? *in.settings : none;
    const bool autoExposure = in.settings && s.autoExposure && lum_;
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
    ID3D11ShaderResourceView* none5[5] = {};

    // 自動露出: log の明るさ -> 平均 -> 前の EV から近づける。
    if (autoExposure) {
        ID3D11ShaderResourceView* src = in.hdrView;
        if (in.samples > 1) {
            ctx->ResolveSubresource(resolved_.Get(), 0, in.hdr, 0, DXGI_FORMAT_R16G16B16A16_FLOAT);
            src = resolvedView_.Get();
        }
        ID3D11RenderTargetView* lumTarget = lumTarget_.Get();
        ctx->OMSetRenderTargets(1, &lumTarget, nullptr);
        const D3D11_VIEWPORT lv{0, 0, static_cast<float>(kLumSize), static_cast<float>(kLumSize), 0, 1};
        ctx->RSSetViewports(1, &lv);
        ctx->PSSetShaderResources(2, 1, &src);
        ctx->PSSetShader(p.lum.Get(), nullptr, 0);
        ctx->Draw(3, 0);
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        ctx->PSSetShaderResources(2, 1, none5);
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
        ctx->PSSetShaderResources(3, 2, none5);
        evNow_ = next;
        history_ = true;
    } else {
        history_ = false;  // (次に自動露出をオンにしたら、すぐ合わせる)
    }

    // 仕上げ: 8 ビットの描き先へ。
    ctx->OMSetRenderTargets(1, &in.target, nullptr);
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(in.width), static_cast<float>(in.height), 0, 1};
    ctx->RSSetViewports(1, &vp);
    ID3D11ShaderResourceView* views[2] = {in.hdrView, autoExposure ? evView_[evNow_].Get() : nullptr};
    ctx->PSSetShaderResources(0, 2, views);
    ctx->PSSetShader(p.finish.Get(), nullptr, 0);
    ctx->Draw(3, 0);
    ctx->PSSetShaderResources(0, 5, none5);
    return true;
}

}  // namespace rm::space3d
