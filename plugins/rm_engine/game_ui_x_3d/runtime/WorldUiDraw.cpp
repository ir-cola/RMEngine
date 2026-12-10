#include "rm_engine/game_ui_x_3d/runtime/WorldUiDraw.h"

#include "base/Log.h"
#include "rm_engine/game_ui_x_3d/runtime/Register.h"
#include "rm_engine/game_ui/runtime/Language.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/game_ui/runtime/UiLayout.h"
#include "rm_engine/game_ui/runtime/UiRenderer.h"
#include "rm_engine/game_ui_x_3d/runtime/WorldUi.h"

#include <d2d1_1.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#pragma comment(lib, "d3dcompiler.lib")

namespace rm::game_ui_x_3d {

namespace {

template <class T>
using Ptr = Microsoft::WRL::ComPtr<T>;

constexpr uint32_t kAtlasSmall = 2048;  // 板の絵を並べる 1 枚の絵の一辺 (入りきらなければ次の大きさに)
constexpr uint32_t kAtlasLarge = 4096;
constexpr UINT kMips = 4;                // 縮めた絵の数 (遠くの小さな板の文字がちらつかない)
constexpr float kPad = 8;                // 板どうしの間 (縮めた絵で隣の板がにじまない: 4 段目で 1 ドット)
constexpr float kMaxBoardPixels = 1024;  // 1 枚の板の絵の長い辺の上限
constexpr float kReferenceHeight = 1080;  // WorldUi.cpp と同じ: 「画面の上の大きさ」の 1 倍の画面の高さ
constexpr size_t kProbeSlots = 3;         // 深度の読み戻しを待つ間 (待たずに 2 つ前の物を読む)
constexpr UINT kProbeSlot = 2;            // 深度を読むシェーダーの絵の口 (t2: 1 つのサンプル / t3: マルチサンプル)

const char kHlsl[] = R"(
cbuffer WorldUi : register(b4) {
    float4x4 boardViewProj;
    float4 probeAt;  // xy: 深度を読むピクセル
};
Texture2D boardAtlas : register(t0);
SamplerState boardSampler : register(s0);
struct BoardIn {
    float3 pos : POSITION;
    float2 uv : TEXCOORD0;
    float alpha : COLOR0;
};
struct BoardOut {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
    float alpha : COLOR0;
};
BoardOut BoardVS(BoardIn i) {
    BoardOut o;
    o.pos = mul(boardViewProj, float4(i.pos, 1));
    o.uv = i.uv;
    o.alpha = i.alpha;
    return o;
}
float4 BoardPS(BoardOut i) : SV_Target {
    // (絵は Direct2D のアルファを掛けた色。描き先は仕上げの後の 8 ビットの絵: 画面の色のまま)
    return boardAtlas.Sample(boardSampler, i.uv) * i.alpha;
}
float4 ProbeVS(uint id : SV_VertexID) : SV_Position {
    float2 p = float2((id << 1) & 2, id & 2);
    return float4(p * float2(2, -2) + float2(-1, 1), 0, 1);
}
Texture2D<float> probeDepth : register(t2);
float ProbePS(float4 pos : SV_Position) : SV_Target {
    return probeDepth.Load(int3(probeAt.xy, 0));
}
Texture2DMS<float> probeDepthMs : register(t3);
float ProbeMsPS(float4 pos : SV_Position) : SV_Target {
    return probeDepthMs.Load(int2(probeAt.xy), 0);
}
)";

struct BoardVertex {
    float pos[3];
    float uv[2];
    float alpha;
};
static_assert(sizeof(BoardVertex) == 24, "BoardIn と合わせる");

struct Constants {
    float viewProj[16];
    float probe[4];
};
static_assert(sizeof(Constants) % 16 == 0);

bool Compile(const char* entry, const char* target, Ptr<ID3DBlob>& out, std::string& error) {
    Ptr<ID3DBlob> messages;
    const HRESULT hr = D3DCompile(kHlsl, sizeof(kHlsl) - 1, "worldui", nullptr, nullptr, entry, target,
                                  D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &messages);
    if (SUCCEEDED(hr)) return true;
    error = std::string(entry) + (messages ? std::string(": ") + static_cast<const char*>(messages->GetBufferPointer()) : std::string());
    return false;
}

// 1 単位を絵の何ピクセルにするか: その板が画面で一番大きく見えるときくらい (× 絵の細かさ)。長い辺は kMaxBoardPixels まで。
float PixelsPerUnit(const UiWorld& w, Vec2 canvas, float viewHeight) {
    float k = 1;
    const float screen = w.screenScale * viewHeight / kReferenceHeight;
    switch (w.size) {
        case BoardSize::Screen: k = screen; break;
        case BoardSize::World: k = 1; break;
        case BoardSize::Clamped: k = screen * std::max(w.maxScale, w.minScale); break;
    }
    k *= std::clamp(w.quality, 0.25f, 4.f);
    k = std::min(k, kMaxBoardPixels / std::max(canvas.x, canvas.y));
    return std::max(k, 0.01f);
}

// 左上から行ごとに詰める。
struct Packer {
    float size = 0;
    float x = kPad, y = kPad, row = 0;
    std::optional<Vec2> Put(Vec2 px) {
        if (px.x + kPad * 2 > size || px.y + kPad * 2 > size) return std::nullopt;
        if (x + px.x + kPad > size) {
            x = kPad;
            y += row + kPad;
            row = 0;
        }
        if (y + px.y + kPad > size) return std::nullopt;
        const Vec2 at{x, y};
        x += px.x + kPad;
        row = std::max(row, px.y);
        return at;
    }
};

class WorldUiDraw final : public game_x_3d::WorldDrawer {
public:
    void Prepare(const game_x_3d::WorldDrawFrame& f, std::vector<space3d::ExtraDraw>& out) override {
        // ゲームの絵 (エディターのゲームビュー・書き出したゲーム): マウスの所の深度を読む (マウスが頼んでいるときだけ)。
        const bool gamePicture = !f.picture || std::strcmp(f.picture, "game") == 0;
        if (!gamePicture || !AskedPointerDepth() || !Ready(f.gfx)) return;
        out.push_back([this](const space3d::ExtraDrawContext& ec) { Probe(ec); });
    }

    void PrepareOverlays(const game_x_3d::WorldDrawFrame& f, std::vector<space3d::ExtraDraw>& out) override {
        items_.clear();
        animating_ = false;
        if (f.playing != wasPlaying_) {
            wasPlaying_ = f.playing;
            renderer_.ResetVideos();
        }
        if (!f.world || std::none_of(f.scene.Entities().begin(), f.scene.Entities().end(), [](const auto& e) { return OwnsCanvas(e); })) return;
        if (!Ready(f.gfx)) return;
        // 板の絵を 1 枚の絵に並べる (入りきらなければ大きな絵でもう一度)。
        game_ui::UiTree tree;
        bool overflow = false;
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (!Atlas(f.gfx, atlasSize_)) return;
            items_.clear();
            overflow = false;
            Packer packer{static_cast<float>(atlasSize_)};
            game_ui::UiElsewhere boards;
            boards.owns = [](const game_production::SceneEntity& e) { return OwnsCanvas(e); };
            boards.onlyElsewhere = true;
            boards.place = [&](const game_production::SceneEntity& canvas, int) -> std::optional<game_ui::Affine> {
                const space3d::Mat4* world = f.world(canvas.data.id);
                const UiWorld* w = WorldOf(canvas);
                if (!world || !w) return std::nullopt;  // (切ってある・Transform が無い)
                const Vec2 size = CanvasSize(canvas);
                const float ppu = PixelsPerUnit(*w, size, lastHeight_);
                const Vec2 px{std::ceil(size.x * ppu), std::ceil(size.y * ppu)};
                const std::optional<Vec2> at = packer.Put(px);
                if (!at) {
                    overflow = true;
                    return std::nullopt;
                }
                items_.push_back({canvas.data.id, *world, *w, size, {at->x, at->y, px.x, px.y}});
                return game_ui::Translate(*at) * game_ui::Scaling(ppu, ppu);
            };
            tree = game_ui::BuildUi(f.scene, game_ui::UiScreen{}, {}, &boards);
            if (!overflow || atlasSize_ >= kAtlasLarge) break;
            atlasSize_ = kAtlasLarge;
        }
        if (overflow && !toldFull_) {
            toldFull_ = true;
            log::Warn("3D の世界の UI: 板が多すぎて (または大きすぎて) 一部を描けません。「絵の細かさ」を下げるか、キャンバスを小さくしてください");
        }
        if (items_.empty()) return;
        // 中身: 画面の UI と同じ UiRenderer で (文字の表のキーも同じ)。
        static const game_production::LanguageSettings kNoLanguage{};
        language_.Refresh(f.settings ? f.settings->language : kNoLanguage, f.asset, f.playing);
        renderer_.SetLanguage(language_.Book(), language_.Current());
        // (動画はゲームの絵だけで再生する: シーンビューでも鳴らすと音が 2 つになる)
        const bool gamePicture = !f.picture || std::strcmp(f.picture, "game") == 0;
        renderer_.SetPlaying(gamePicture && f.playing && f.dt > 0);
        dc_->SetTarget(target_.Get());
        dc_->BeginDraw();
        dc_->SetTransform(D2D1::Matrix3x2F::Identity());
        dc_->Clear(D2D1::ColorF(0, 0, 0, 0));
        for (const Item& it : items_) {
            dc_->PushAxisAlignedClip(D2D1::RectF(it.pixels.x, it.pixels.y, it.pixels.x + it.pixels.w, it.pixels.y + it.pixels.h), D2D1_ANTIALIAS_MODE_ALIASED);
            renderer_.Draw(dc_.Get(), f.gfx, game_ui::OnlyCanvas(tree, it.entity), game_ui::Affine{}, f.asset);
            dc_->PopAxisAlignedClip();
        }
        const HRESULT hr = dc_->EndDraw();
        dc_->SetTarget(nullptr);
        if (FAILED(hr)) {
            if (hr == D2DERR_RECREATE_TARGET) f.gfx.MarkLost();
            items_.clear();
            return;
        }
        ID3D11DeviceContext* ctx = f.gfx.D3DContext();
        ctx->CopySubresourceRegion(mips_.Get(), 0, 0, 0, 0, targetTexture_.Get(), 0, nullptr);
        ctx->GenerateMips(mipsSrv_.Get());
        animating_ = game_ui::UiRenderer::Animates(tree);
        out.push_back([this](const space3d::ExtraDrawContext& ec) { DrawBoards(ec); });
    }

    bool Animating() const override { return animating_; }

private:
    struct Item {
        int entity = 0;
        space3d::Mat4 world;
        UiWorld look;
        Vec2 size;
        game_ui::UiBox pixels;  // アトラスの中の四角 (ピクセル)
    };

    // シェーダーと状態 (新しいデバイスのたびに作り直す)。
    bool Ready(platform::Gfx& gfx) {
        if (generation_ != gfx.Generation()) {
            generation_ = gfx.Generation();
            DropGpu();
            ID3D11Device* device = gfx.D3D();
            if (!device || !gfx.D2D()) {
                failed_ = true;
                return false;
            }
            std::string error;
            Ptr<ID3DBlob> boardVs, boardPs, probeVs, probePs, probeMsPs;
            D3D11_BLEND_DESC bl{};
            bl.RenderTarget[0].BlendEnable = TRUE;
            bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
            bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
            bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
            bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
            bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
            bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
            bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            D3D11_RASTERIZER_DESC rd{};
            rd.FillMode = D3D11_FILL_SOLID;
            rd.CullMode = D3D11_CULL_NONE;
            rd.DepthClipEnable = TRUE;
            rd.MultisampleEnable = TRUE;
            D3D11_DEPTH_STENCIL_DESC front{};
            front.DepthEnable = TRUE;
            front.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
            front.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
            D3D11_DEPTH_STENCIL_DESC behind = front;
            behind.DepthFunc = D3D11_COMPARISON_GREATER;
            D3D11_DEPTH_STENCIL_DESC always{};
            always.DepthEnable = FALSE;
            always.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
            always.DepthFunc = D3D11_COMPARISON_ALWAYS;
            D3D11_SAMPLER_DESC sd{};
            sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            sd.MaxLOD = D3D11_FLOAT32_MAX;
            D3D11_BUFFER_DESC cd{};
            cd.Usage = D3D11_USAGE_DEFAULT;
            cd.ByteWidth = sizeof(Constants);
            cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            D3D11_TEXTURE2D_DESC pd{};
            pd.Width = pd.Height = 1;
            pd.MipLevels = pd.ArraySize = 1;
            pd.Format = DXGI_FORMAT_R32_FLOAT;
            pd.SampleDesc.Count = 1;
            pd.Usage = D3D11_USAGE_DEFAULT;
            pd.BindFlags = D3D11_BIND_RENDER_TARGET;
            D3D11_TEXTURE2D_DESC sdesc = pd;
            sdesc.Usage = D3D11_USAGE_STAGING;
            sdesc.BindFlags = 0;
            sdesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            const D3D11_INPUT_ELEMENT_DESC layout[] = {
                {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"COLOR", 0, DXGI_FORMAT_R32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0},
            };
            bool ok = Compile("BoardVS", "vs_4_0", boardVs, error) && Compile("BoardPS", "ps_4_0", boardPs, error) &&
                      Compile("ProbeVS", "vs_4_0", probeVs, error) && Compile("ProbePS", "ps_4_0", probePs, error) &&
                      Compile("ProbeMsPS", "ps_4_1", probeMsPs, error);
            ok = ok && SUCCEEDED(device->CreateVertexShader(boardVs->GetBufferPointer(), boardVs->GetBufferSize(), nullptr, &boardVs_)) &&
                 SUCCEEDED(device->CreatePixelShader(boardPs->GetBufferPointer(), boardPs->GetBufferSize(), nullptr, &boardPs_)) &&
                 SUCCEEDED(device->CreateVertexShader(probeVs->GetBufferPointer(), probeVs->GetBufferSize(), nullptr, &probeVs_)) &&
                 SUCCEEDED(device->CreatePixelShader(probePs->GetBufferPointer(), probePs->GetBufferSize(), nullptr, &probePs_)) &&
                 SUCCEEDED(device->CreatePixelShader(probeMsPs->GetBufferPointer(), probeMsPs->GetBufferSize(), nullptr, &probeMsPs_)) &&
                 SUCCEEDED(device->CreateInputLayout(layout, 3, boardVs->GetBufferPointer(), boardVs->GetBufferSize(), &layout_)) &&
                 SUCCEEDED(device->CreateBuffer(&cd, nullptr, &cb_)) && SUCCEEDED(device->CreateBlendState(&bl, &blend_)) &&
                 SUCCEEDED(device->CreateRasterizerState(&rd, &raster_)) && SUCCEEDED(device->CreateDepthStencilState(&front, &front_)) &&
                 SUCCEEDED(device->CreateDepthStencilState(&behind, &behind_)) && SUCCEEDED(device->CreateDepthStencilState(&always, &always_)) &&
                 SUCCEEDED(device->CreateSamplerState(&sd, &sampler_)) && SUCCEEDED(device->CreateTexture2D(&pd, nullptr, &probeTexture_)) &&
                 SUCCEEDED(device->CreateRenderTargetView(probeTexture_.Get(), nullptr, &probeRtv_)) &&
                 SUCCEEDED(gfx.D2D()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc_));
            for (size_t i = 0; ok && i < kProbeSlots; ++i) ok = SUCCEEDED(device->CreateTexture2D(&sdesc, nullptr, &probes_[i].staging));
            if (!ok) {
                log::Error("3D の世界の UI を描く準備ができません: {}", error.empty() ? std::string("GPU のものを作れません") : error);
                DropGpu();
                failed_ = true;
            } else {
                dc_->SetDpi(96.f, 96.f);
                dc_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
                device_ = device;
            }
        }
        return !failed_ && boardVs_;
    }

    void DropGpu() {
        boardVs_.Reset(), boardPs_.Reset(), probeVs_.Reset(), probePs_.Reset(), probeMsPs_.Reset();
        layout_.Reset(), cb_.Reset(), vb_.Reset(), blend_.Reset(), raster_.Reset();
        front_.Reset(), behind_.Reset(), always_.Reset(), sampler_.Reset();
        probeTexture_.Reset(), probeRtv_.Reset();
        for (ProbeSlot& p : probes_) p = {};
        dc_.Reset(), target_.Reset(), targetTexture_.Reset(), mips_.Reset(), mipsSrv_.Reset();
        madeSize_ = 0;
        capacity_ = 0;
        device_ = nullptr;
        failed_ = false;
        renderer_.Forget();  // (前のデバイスの絵とブラシ)
    }

    // 板の絵の入れ物 (Direct2D が描く 1 段の絵と、縮めた絵を持つ読む絵)。
    bool Atlas(platform::Gfx& gfx, uint32_t size) {
        if (madeSize_ == size && target_) return true;
        target_.Reset(), targetTexture_.Reset(), mips_.Reset(), mipsSrv_.Reset();
        madeSize_ = 0;
        ID3D11Device* device = gfx.D3D();
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = size;
        td.MipLevels = td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        D3D11_TEXTURE2D_DESC md = td;
        md.MipLevels = kMips;
        md.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        Ptr<IDXGISurface> surface;
        if (!device || FAILED(device->CreateTexture2D(&td, nullptr, &targetTexture_)) || FAILED(targetTexture_.As(&surface)) ||
            FAILED(device->CreateTexture2D(&md, nullptr, &mips_)) || FAILED(device->CreateShaderResourceView(mips_.Get(), nullptr, &mipsSrv_))) {
            log::Error("3D の世界の UI: 板の絵 ({0} x {0}) を作れません", size);
            return false;
        }
        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                                                                      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f, 96.f);
        if (FAILED(dc_->CreateBitmapFromDxgiSurface(surface.Get(), &props, &target_))) {
            log::Error("3D の世界の UI: 板の絵に Direct2D で描けません");
            return false;
        }
        madeSize_ = size;
        return true;
    }

    // 頂点の入れ物 (足りなければ大きく作り直す)。
    bool Vertices(size_t count) {
        if (count <= capacity_ && vb_) return true;
        size_t want = 1024;
        while (want < count) want *= 2;
        D3D11_BUFFER_DESC vd{};
        vd.Usage = D3D11_USAGE_DYNAMIC;
        vd.ByteWidth = static_cast<UINT>(want * sizeof(BoardVertex));
        vd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        vd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        vb_.Reset();
        capacity_ = 0;
        if (!device_ || FAILED(device_->CreateBuffer(&vd, nullptr, &vb_))) return false;
        capacity_ = want;
        return true;
    }

    // 板を描く (仕上げの後: 描き先は 8 ビットの絵、深度は場面のもの)。
    void DrawBoards(const space3d::ExtraDrawContext& ec) {
        if (ec.height > 0) lastHeight_ = static_cast<float>(ec.height);
        if (!boardVs_ || !mipsSrv_ || items_.empty()) return;
        struct Placed {
            const Item* item;
            Board board;
        };
        std::vector<Placed> placed;
        placed.reserve(items_.size());
        for (const Item& it : items_) {
            if (const std::optional<Board> b = PlaceBoard(it.look, it.world, it.size, ec.view, ec.projection)) placed.push_back({&it, *b});
        }
        // 奥から手前へ (透けるので)。
        std::stable_sort(placed.begin(), placed.end(), [](const Placed& a, const Placed& b) { return a.board.distance > b.board.distance; });
        std::vector<BoardVertex> front, behind, always;
        const float inv = 1.f / static_cast<float>(madeSize_);
        auto quad = [&](std::vector<BoardVertex>& out, const Placed& p, float alpha) {
            const game_ui::UiBox& r = p.item->pixels;
            const float u0 = r.x * inv, v0 = r.y * inv, u1 = (r.x + r.w) * inv, v1 = (r.y + r.h) * inv;
            const float uv[4][2] = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
            for (const int k : {0, 1, 2, 0, 2, 3}) {
                const Vec3 c = p.board.corners[static_cast<size_t>(k)];
                out.push_back({{c.x, c.y, c.z}, {uv[k][0], uv[k][1]}, alpha});
            }
        };
        for (const Placed& p : placed) {
            const float a = std::clamp(p.board.alpha, 0.f, 1.f);
            switch (p.item->look.depth) {
                case BoardDepth::OnTop: quad(always, p, a); break;
                case BoardDepth::Hidden: quad(front, p, a); break;
                case BoardDepth::Faded:
                    quad(front, p, a);
                    if (p.item->look.hiddenAlpha > 0) quad(behind, p, a * std::clamp(p.item->look.hiddenAlpha, 0.f, 1.f));
                    break;
            }
        }
        const size_t total = front.size() + behind.size() + always.size();
        if (total == 0 || !Vertices(total)) return;
        ID3D11DeviceContext* ctx = ec.ctx;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(vb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return;
        auto* dst = static_cast<BoardVertex*>(mapped.pData);
        for (const auto* list : {&front, &behind, &always}) {
            if (!list->empty()) std::memcpy(dst, list->data(), list->size() * sizeof(BoardVertex));
            dst += list->size();
        }
        ctx->Unmap(vb_.Get(), 0);
        Constants k{};
        const space3d::Mat4 viewProj = ec.projection * ec.view;
        std::memcpy(k.viewProj, &viewProj.m[0][0], sizeof(k.viewProj));
        ctx->UpdateSubresource(cb_.Get(), 0, nullptr, &k, 0, 0);
        const float factor[4] = {};
        ctx->OMSetBlendState(blend_.Get(), factor, 0xFFFFFFFF);
        ctx->RSSetState(raster_.Get());
        ID3D11Buffer* cb = cb_.Get();
        ID3D11Buffer* vb = vb_.Get();
        const UINT stride = sizeof(BoardVertex), offset = 0;
        ID3D11ShaderResourceView* srv = mipsSrv_.Get();
        ID3D11SamplerState* sampler = sampler_.Get();
        ctx->IASetInputLayout(layout_.Get());
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetConstantBuffers(4, 1, &cb);
        ctx->VSSetShader(boardVs_.Get(), nullptr, 0);
        ctx->PSSetShader(boardPs_.Get(), nullptr, 0);
        ctx->PSSetShaderResources(0, 1, &srv);
        ctx->PSSetSamplers(0, 1, &sampler);
        UINT first = 0;
        const std::pair<const std::vector<BoardVertex>*, ID3D11DepthStencilState*> passes[] = {
            {&front, front_.Get()}, {&behind, behind_.Get()}, {&always, always_.Get()}};
        for (const auto& [list, state] : passes) {
            if (!list->empty()) {
                ctx->OMSetDepthStencilState(state, 0);
                ctx->Draw(static_cast<UINT>(list->size()), first);
            }
            first += static_cast<UINT>(list->size());
        }
        // (結んだ物を外す。描き先・混ぜ方・深度・ラスタライザーはレンダラーが戻す)
        ID3D11Buffer* noCb = nullptr;
        ID3D11ShaderResourceView* noSrv = nullptr;
        ID3D11SamplerState* noSampler = nullptr;
        const UINT zero = 0;
        ctx->VSSetConstantBuffers(4, 1, &noCb);
        ctx->PSSetShaderResources(0, 1, &noSrv);
        ctx->PSSetSamplers(0, 1, &noSampler);
        ctx->IASetVertexBuffers(0, 1, &noCb, &zero, &zero);
    }

    // マウスの所の場面の深度を 1 点だけ読む (1x1 の絵に描いて写し、2 つ前の写しを待たずに読む)。
    void Probe(const space3d::ExtraDrawContext& ec) {
        const std::optional<Vec2> asked = AskedPointerDepth();
        if (!asked || !ec.depth || ec.width == 0 || ec.height == 0 || !probeVs_) return;
        ID3D11DeviceContext* ctx = ec.ctx;
        const float px = std::clamp(std::floor(asked->x * static_cast<float>(ec.width)), 0.f, static_cast<float>(ec.width - 1));
        const float py = std::clamp(std::floor(asked->y * static_cast<float>(ec.height)), 0.f, static_cast<float>(ec.height - 1));
        // 今の状態を取っておく (ExtraDraw は変えたものを戻さないといけない: 後にほかのプラグインが描く)。
        Ptr<ID3D11RenderTargetView> rtvBefore;
        Ptr<ID3D11DepthStencilView> dsvBefore;
        ctx->OMGetRenderTargets(1, &rtvBefore, &dsvBefore);
        UINT viewports = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        std::array<D3D11_VIEWPORT, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE> vpBefore{};
        ctx->RSGetViewports(&viewports, vpBefore.data());
        Ptr<ID3D11VertexShader> vsBefore;
        Ptr<ID3D11PixelShader> psBefore;
        ctx->VSGetShader(&vsBefore, nullptr, nullptr);
        ctx->PSGetShader(&psBefore, nullptr, nullptr);
        ID3D11ShaderResourceView* srvRaw[2] = {};
        ctx->PSGetShaderResources(kProbeSlot, 2, srvRaw);
        Ptr<ID3D11ShaderResourceView> srvBefore[2];
        srvBefore[0].Attach(srvRaw[0]);
        srvBefore[1].Attach(srvRaw[1]);
        Ptr<ID3D11Buffer> cbBefore;
        ctx->PSGetConstantBuffers(4, 1, &cbBefore);
        Ptr<ID3D11InputLayout> layoutBefore;
        ctx->IAGetInputLayout(&layoutBefore);
        D3D11_PRIMITIVE_TOPOLOGY topologyBefore{};
        ctx->IAGetPrimitiveTopology(&topologyBefore);
        Ptr<ID3D11BlendState> blendBefore;
        float factorBefore[4] = {};
        UINT maskBefore = 0xFFFFFFFF;
        ctx->OMGetBlendState(&blendBefore, factorBefore, &maskBefore);
        Ptr<ID3D11DepthStencilState> depthBefore;
        UINT stencilBefore = 0;
        ctx->OMGetDepthStencilState(&depthBefore, &stencilBefore);
        Ptr<ID3D11RasterizerState> rasterBefore;
        ctx->RSGetState(&rasterBefore);

        Constants k{};
        k.probe[0] = px, k.probe[1] = py;
        ctx->UpdateSubresource(cb_.Get(), 0, nullptr, &k, 0, 0);
        ID3D11RenderTargetView* rtv = probeRtv_.Get();
        ctx->OMSetRenderTargets(1, &rtv, nullptr);  // (深度を描き先から外してから読む)
        const D3D11_VIEWPORT one{0, 0, 1, 1, 0, 1};
        ctx->RSSetViewports(1, &one);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(probeVs_.Get(), nullptr, 0);
        const bool ms = ec.samples > 1;
        ctx->PSSetShader(ms ? probeMsPs_.Get() : probePs_.Get(), nullptr, 0);
        ID3D11ShaderResourceView* srvs[2] = {ms ? nullptr : ec.depth, ms ? ec.depth : nullptr};
        ctx->PSSetShaderResources(kProbeSlot, 2, srvs);
        ID3D11Buffer* cb = cb_.Get();
        ctx->PSSetConstantBuffers(4, 1, &cb);
        ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        ctx->OMSetDepthStencilState(always_.Get(), 0);
        ctx->RSSetState(raster_.Get());
        ctx->Draw(3, 0);

        // 戻す。
        ID3D11ShaderResourceView* none[2] = {};
        ctx->PSSetShaderResources(kProbeSlot, 2, none);
        ctx->OMSetRenderTargets(1, rtvBefore.GetAddressOf(), dsvBefore.Get());
        ctx->RSSetViewports(viewports, vpBefore.data());
        ctx->VSSetShader(vsBefore.Get(), nullptr, 0);
        ctx->PSSetShader(psBefore.Get(), nullptr, 0);
        ID3D11ShaderResourceView* restore[2] = {srvBefore[0].Get(), srvBefore[1].Get()};
        ctx->PSSetShaderResources(kProbeSlot, 2, restore);
        ctx->PSSetConstantBuffers(4, 1, cbBefore.GetAddressOf());
        ctx->IASetInputLayout(layoutBefore.Get());
        ctx->IASetPrimitiveTopology(topologyBefore);
        ctx->OMSetBlendState(blendBefore.Get(), factorBefore, maskBefore);
        ctx->OMSetDepthStencilState(depthBefore.Get(), stencilBefore);
        ctx->RSSetState(rasterBefore.Get());

        // 写して、2 つ前に写した物を読む (まだなら待たない)。
        ProbeSlot& now = probes_[probeNext_];
        ctx->CopyResource(now.staging.Get(), probeTexture_.Get());
        now.at = *asked;
        now.inverse = space3d::Inverse(ec.projection * ec.view).value_or(space3d::Mat4{});
        now.written = true;
        probeNext_ = (probeNext_ + 1) % kProbeSlots;
        ProbeSlot& old = probes_[probeNext_];
        if (old.written) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(old.staging.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m))) {
                PointerDepth d;
                std::memcpy(&d.depth, m.pData, sizeof(float));
                ctx->Unmap(old.staging.Get(), 0);
                d.at = old.at;
                d.inverseViewProjection = old.inverse;
                d.valid = true;
                SetPointerDepth(d);
                old.written = false;
            }
        }
    }

    struct ProbeSlot {
        Ptr<ID3D11Texture2D> staging;
        Vec2 at{0, 0};
        space3d::Mat4 inverse;
        bool written = false;
    };

    std::vector<Item> items_;
    game_ui::UiRenderer renderer_;
    game_ui::LanguageView language_;
    bool wasPlaying_ = false;
    bool animating_ = false;
    bool toldFull_ = false;
    float lastHeight_ = kReferenceHeight;  // 前に描いた絵の高さ (ピクセル): 画面の大きさの板の絵の細かさ
    uint32_t atlasSize_ = kAtlasSmall;

    uint64_t generation_ = ~uint64_t{0};
    bool failed_ = false;
    ID3D11Device* device_ = nullptr;
    Ptr<ID3D11VertexShader> boardVs_, probeVs_;
    Ptr<ID3D11PixelShader> boardPs_, probePs_, probeMsPs_;
    Ptr<ID3D11InputLayout> layout_;
    Ptr<ID3D11Buffer> cb_, vb_;
    size_t capacity_ = 0;
    Ptr<ID3D11BlendState> blend_;
    Ptr<ID3D11RasterizerState> raster_;
    Ptr<ID3D11DepthStencilState> front_, behind_, always_;
    Ptr<ID3D11SamplerState> sampler_;
    Ptr<ID2D1DeviceContext> dc_;
    Ptr<ID2D1Bitmap1> target_;
    Ptr<ID3D11Texture2D> targetTexture_, mips_;
    Ptr<ID3D11ShaderResourceView> mipsSrv_;
    uint32_t madeSize_ = 0;
    Ptr<ID3D11Texture2D> probeTexture_;
    Ptr<ID3D11RenderTargetView> probeRtv_;
    std::array<ProbeSlot, kProbeSlots> probes_{};
    size_t probeNext_ = 0;
};

}  // namespace

std::unique_ptr<game_x_3d::WorldDrawer> CreateWorldUiDraw() { return std::make_unique<WorldUiDraw>(); }

const game_x_3d::WorldDrawInfo& WorldDrawPart() {
    static const game_x_3d::WorldDrawInfo kDraw{&CreateWorldUiDraw};
    return kDraw;
}

namespace {

// 書き出したゲームが ゲーム UI × 3D について登録するもの (生成された main が下の C の名前で呼ぶ): ランタイムの部分と、
// 板を描く物。
void RegisterForGame(RuntimeRegistry& registry) {
    RegisterRuntime(registry);
    registry.Contribute(game_x_3d::kWorldDrawPoint, WorldDrawPart());
}

}  // namespace

}  // namespace rm::game_ui_x_3d

RM_RUNTIME_ENTRY(rm_engine, game_ui_x_3d, rm::game_ui_x_3d::RegisterForGame)
