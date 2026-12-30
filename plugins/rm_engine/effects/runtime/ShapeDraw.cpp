#include "rm_engine/effects/runtime/ShapeDraw.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cstring>
#include <format>
#include <iterator>
#include <utility>

#pragma comment(lib, "d3dcompiler.lib")

namespace rm::effects {

using Microsoft::WRL::ComPtr;

namespace {

constexpr char kShapeHlsl[] = R"(
cbuffer ShapeCB : register(b0) {
    float4x4 ShapeViewProj;
    uint Mode;       // 0: 板、1: 輪
    uint Shape;      // 板の形 (BoardShape の番号)
    uint HasImage;
    float Softness;  // 輪の縁のぼかし
    uint First;      // この形の最初の頂点 (Direct3D 11 の SV_VertexID は、Draw の始まりの番号を含まない)
    uint3 ShapePad;
};

struct ShapeVertex {
    float3 position;
    float2 uv;
    float4 color;
};
StructuredBuffer<ShapeVertex> ShapeVertices : register(t0);
Texture2D ShapeImage : register(t1);
SamplerState ClampSampler : register(s0);
SamplerState WrapSampler : register(s1);

struct ShapeOut {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

ShapeOut ShapeVS(uint vertex : SV_VertexID) {
    ShapeVertex v = ShapeVertices[First + vertex];
    ShapeOut o;
    o.position = mul(ShapeViewProj, float4(v.position, 1));
    o.uv = v.uv;
    o.color = v.color;
    return o;
}

// 色は画面の色 (sRGB)。描き先は 3D の HDR の絵 (線形の光) なので直す (パーティクルと同じ)。
float3 ShapeLight(float3 c) {
    c = saturate(c);
    return c <= 0.04045 ? c / 12.92 : pow(abs((c + 0.055) / 1.055), 2.4);
}

float RingAt(float r, float at, float half) { return 1 - smoothstep(half * 0.5, half, abs(r - at)); }

// 絵の無い板の形 (uv 0..1 の中)。
float BoardMask(uint shape, float2 uv) {
    float2 p = uv * 2 - 1;
    float r = length(p);
    if (shape == 0) { float x = saturate(1 - r); return x * x; }                          // ぼんやりした丸
    if (shape == 1) return 1 - smoothstep(0.9, 1.0, r);                                     // くっきりした丸
    if (shape == 2) return max(RingAt(r, 0.9, 0.05), max(RingAt(r, 0.66, 0.03), RingAt(r, 0.5, 0.015)));  // 輪の線 (魔法陣)
    if (shape == 3) {                                                                        // 光の十字
        float streak = exp(-abs(p.y) * 28) * saturate(1 - abs(p.x)) + exp(-abs(p.x) * 28) * saturate(1 - abs(p.y));
        float core = saturate(1 - r * 2.2);
        return saturate(streak + core * core);
    }
    return 1 - smoothstep(0.92, 1.0, max(abs(p.x), abs(p.y)));                              // 四角
}

float4 ShapePS(ShapeOut i) : SV_Target {
    float3 rgb = i.color.rgb;
    float a = i.color.a;
    if (HasImage != 0) {
        float4 t = Mode == 1 ? ShapeImage.Sample(WrapSampler, i.uv) : ShapeImage.Sample(ClampSampler, i.uv);
        rgb *= t.rgb;
        a *= t.a;
    } else if (Mode == 0) {
        a *= BoardMask(Shape, i.uv);
    } else if (Softness > 0) {
        a *= saturate(min(i.uv.y, 1 - i.uv.y) / (Softness * 0.5));
    }
    return float4(ShapeLight(rgb), saturate(a));
}
)";

struct ShapeConstants {
    float viewProj[16];
    uint32_t mode;
    uint32_t shape;
    uint32_t hasImage;
    float softness;
    uint32_t first;
    uint32_t pad[3];
};
static_assert(sizeof(ShapeConstants) == 96);

bool Compile(const char* entry, const char* target, ComPtr<ID3DBlob>& code, std::string& error) {
    ComPtr<ID3DBlob> errors;
    const HRESULT hr = D3DCompile(kShapeHlsl, sizeof(kShapeHlsl) - 1, "effect_shapes", nullptr, nullptr, entry, target,
                                  D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
    if (SUCCEEDED(hr)) return true;
    error = errors ? std::string(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize())
                   : std::format("シェーダーを作れません (0x{:08X})", static_cast<uint32_t>(hr));
    while (!error.empty() && (error.back() == '\n' || error.back() == '\r' || error.back() == '\0')) error.pop_back();
    return false;
}

}  // namespace

std::string_view ShapeShaderHlsl() { return {kShapeHlsl, sizeof(kShapeHlsl) - 1}; }

// デバイスごとの物 (デバイスが変わったら作り直す)。
struct ShapeRenderer::Gpu {
    ID3D11Device* device = nullptr;  // (見分けるだけ。持たない)
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> vb, cb;
    ComPtr<ID3D11ShaderResourceView> vbView;
    size_t vbCount = 0;
    ComPtr<ID3D11BlendState> add, alpha;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11SamplerState> clamp, wrap;
    std::string error;
};

ShapeRenderer::ShapeRenderer() = default;
ShapeRenderer::~ShapeRenderer() = default;

std::vector<std::string> ShapeRenderer::TakeProblems() { return std::exchange(problems_, {}); }

void ShapeRenderer::Draw(ID3D11DeviceContext* ctx, std::span<const ShapeState> shapes, const ShapeView& view, const ImageLookup& images) {
    if (!ctx || shapes.empty()) return;
    ComPtr<ID3D11Device> device;
    ctx->GetDevice(&device);
    if (!device) return;
    if (!gpu_ || gpu_->device != device.Get()) {
        gpu_ = std::make_unique<Gpu>();
        Gpu& g = *gpu_;
        g.device = device.Get();
        ComPtr<ID3DBlob> vs, ps;
        if (Compile("ShapeVS", "vs_5_0", vs, g.error) && Compile("ShapePS", "ps_5_0", ps, g.error)) {
            if (FAILED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &g.vs)) ||
                FAILED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &g.ps))) {
                g.error = "シェーダーを GPU に作れません";
            }
        }
        D3D11_BUFFER_DESC cd{};
        cd.ByteWidth = sizeof(ShapeConstants);
        cd.Usage = D3D11_USAGE_DEFAULT;
        cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        device->CreateBuffer(&cd, nullptr, &g.cb);
        // 重ね方: パーティクルと同じ (足して光らせる: SrcAlpha + One / 普通に重ねる: SrcAlpha + InvSrcAlpha)。絵のアルファは変えない。
        D3D11_BLEND_DESC bd{};
        auto& rt = bd.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = D3D11_BLEND_SRC_ALPHA;
        rt.DestBlend = D3D11_BLEND_ONE;
        rt.BlendOp = D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D11_BLEND_ZERO;
        rt.DestBlendAlpha = D3D11_BLEND_ONE;
        rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        device->CreateBlendState(&bd, &g.add);
        rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        rt.SrcBlendAlpha = D3D11_BLEND_ONE;
        rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        device->CreateBlendState(&bd, &g.alpha);
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;  // (板と輪は両面から見える)
        rd.DepthClipEnable = TRUE;
        device->CreateRasterizerState(&rd, &g.raster);
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        device->CreateSamplerState(&sd, &g.clamp);
        sd.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;  // (輪: 周りに 1 周)
        device->CreateSamplerState(&sd, &g.wrap);
    }
    Gpu& g = *gpu_;
    if (!g.error.empty() || !g.vs || !g.ps || !g.cb) {
        if (!told_) problems_.push_back(std::format("エフェクトの板と輪のシェーダーを作れません: {}", g.error));
        told_ = true;
        return;
    }
    // 頂点: 形ごとの範囲 (形ごとに絵と重ね方が違うので、描くのは形ごと)。
    vertices_.clear();
    struct Range {
        size_t first = 0, count = 0;
    };
    std::vector<Range> ranges;
    ranges.reserve(shapes.size());
    for (const ShapeState& s : shapes) {
        const size_t first = vertices_.size();
        AppendShape(s, view.right, view.up, vertices_);
        ranges.push_back({first, vertices_.size() - first});
    }
    if (vertices_.empty()) return;
    if (!g.vb || g.vbCount < vertices_.size()) {
        g.vb.Reset();
        g.vbView.Reset();
        const size_t count = std::max<size_t>(vertices_.size() * 2, 1024);
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(count * sizeof(ShapeVertex));
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = sizeof(ShapeVertex);
        if (FAILED(device->CreateBuffer(&bd, nullptr, &g.vb)) || FAILED(device->CreateShaderResourceView(g.vb.Get(), nullptr, &g.vbView))) {
            g.vb.Reset();
            g.vbView.Reset();
            g.vbCount = 0;
            return;
        }
        g.vbCount = count;
    }
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx->Map(g.vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    std::memcpy(m.pData, vertices_.data(), vertices_.size() * sizeof(ShapeVertex));
    ctx->Unmap(g.vb.Get(), 0);

    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(g.vs.Get(), nullptr, 0);
    ctx->PSSetShader(g.ps.Get(), nullptr, 0);
    ID3D11ShaderResourceView* vbView = g.vbView.Get();
    ctx->VSSetShaderResources(0, 1, &vbView);
    ID3D11Buffer* cb = g.cb.Get();
    ctx->VSSetConstantBuffers(0, 1, &cb);
    ctx->PSSetConstantBuffers(0, 1, &cb);
    ID3D11SamplerState* samplers[2] = {g.clamp.Get(), g.wrap.Get()};
    ctx->PSSetSamplers(0, 2, samplers);
    ctx->RSSetState(g.raster.Get());
    const float factor[4] = {};
    for (size_t i = 0; i < shapes.size(); ++i) {
        if (ranges[i].count == 0) continue;
        const ShapeState& s = shapes[i];
        ID3D11ShaderResourceView* image = images && !s.image.Empty() ? images(s.image) : nullptr;
        ShapeConstants k{};
        std::copy(std::begin(view.viewProj), std::end(view.viewProj), k.viewProj);
        k.mode = s.kind == ItemKind::Ring ? 1u : 0u;
        k.shape = static_cast<uint32_t>(s.shape);
        k.hasImage = image ? 1u : 0u;
        k.softness = s.softness;
        k.first = static_cast<uint32_t>(ranges[i].first);
        ctx->UpdateSubresource(g.cb.Get(), 0, nullptr, &k, 0, 0);
        ctx->PSSetShaderResources(1, 1, &image);
        ctx->OMSetBlendState(s.blend == ShapeBlend::Add ? g.add.Get() : g.alpha.Get(), factor, 0xFFFFFFFF);
        ctx->Draw(static_cast<UINT>(ranges[i].count), 0);
    }
    ID3D11ShaderResourceView* none = nullptr;
    ID3D11Buffer* noCb = nullptr;
    ctx->VSSetShaderResources(0, 1, &none);
    ctx->PSSetShaderResources(1, 1, &none);
    ctx->VSSetConstantBuffers(0, 1, &noCb);
    ctx->PSSetConstantBuffers(0, 1, &noCb);
}

}  // namespace rm::effects
