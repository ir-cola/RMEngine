#include "rm_engine/particles_x_2d/runtime/ParticleDraw2D.h"

#include "base/Log.h"
#include "rm_engine/game_x_particles/runtime/ParticleRunner.h"
#include "rm_engine/particles_x_2d/runtime/ParticleView2D.h"

#include <dxgi.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <unordered_map>
#include <vector>

namespace rm::particles_x_2d {

namespace {

using game_x_2d::Drawn2D;
using game_x_2d::Placed2D;
using game_x_2d::WorldDraw2DFrame;
using game_x_particles::RunningEffect;

class ParticleDraw2D;

// スプライトの列の 1 つの場所: そこで 1 つのエフェクトを描く。
class Painter final : public space2d::ScreenPainter2D {
public:
    ParticleDraw2D* owner = nullptr;
    particles::EffectPlayer* player = nullptr;
    int entity = 0;
    void Paint(ID2D1DeviceContext* dc, const space2d::ScreenRect& viewport, const space2d::Camera2D& camera) override;
};

class ParticleDraw2D final : public game_x_2d::WorldDrawer2D {
public:
    void Collect(const WorldDraw2DFrame& f, std::vector<Drawn2D>& out) override {
        if (!f.gfx) return;
        gfx_ = f.gfx;
        asset_ = f.asset;
        playing_ = f.playing;
        // 時計: ゲームの時間 (動いている間)、エディターの時計 (止まっている間)。同じフレームの別の画面 (画面分け・
        // 映す絵) では進めず、前の Run のものを描く。
        const double clock = f.playing ? f.animTime : f.time;
        std::span<const RunningEffect> ran = runner_.Running();
        if (!ran_ || clock != clock_) {
            const float dt = !ran_ ? 0.f : static_cast<float>(std::clamp(clock - clock_, 0.0, f.playing ? 1.0 : 0.1));
            ran_ = true;
            clock_ = clock;
            worlds_.clear();
            for (const Placed2D& p : f.placed) {
                if (p.active) worlds_[p.id] = PlaneWorld(p.world);  // (オフ: 動かさない)
            }
            const game_x_particles::RunFrame rf{.scene = f.scene,
                                                .gfx = *f.gfx,
                                                .world = [this](int id) -> const space3d::Mat4* {
                                                    const auto it = worlds_.find(id);
                                                    return it != worlds_.end() ? &it->second : nullptr;
                                                },
                                                .dt = dt,
                                                .playing = f.playing,
                                                .selection = f.selection,
                                                .asset = f.asset,
                                                .name = f.name,
                                                .registry = f.registry,
                                                .picture = f.picture};
            ran = runner_.Run(rf, {});
        }
        painters_.resize(std::max(painters_.size(), ran.size()));
        for (size_t i = 0; i < ran.size(); ++i) {
            const Placed2D* p = game_x_2d::FindPlaced(f.placed, ran[i].entity);
            if (!p) continue;
            if (!painters_[i]) painters_[i] = std::make_unique<Painter>();
            painters_[i]->owner = this;
            painters_[i]->player = ran[i].player;
            painters_[i]->entity = ran[i].entity;
            Drawn2D d;
            d.draw.painter = painters_[i].get();
            // スプライトと同じ前後の鍵。エンティティは 0: シーンビューは印を出したまま (クリックで選べる)。
            d.key = ParticleDrawKey(*p, *ran[i].system);
            out.push_back(d);
        }
    }

    bool Animating() const override { return runner_.Animating(); }

    void PaintOne(ID2D1DeviceContext* dc, const space2d::ScreenRect& viewport, const space2d::Camera2D& camera, particles::EffectPlayer* player, int entity) {
        if (!gfx_ || !player) return;
        // ゲーム (Play・書き出したゲーム) で初めて描いた物を 1 度だけ記録に (tools/check_export.ps1 が確かめる)。
        if (playing_ && told_.insert(entity).second) log::Info("2D のパーティクル: エンティティ {} をスプライトの間に描きました", entity);
        particles::EffectPlayer* const one[] = {player};
        canvas_.Paint(dc, *gfx_, viewport, camera, one,
                      [this](const AssetRef& ref) { return runner_.Image(ref, *gfx_, asset_, !playing_); });
    }

private:
    game_x_particles::ParticleRunner runner_;
    ParticleCanvas2D canvas_;
    std::unordered_map<int, space3d::Mat4> worlds_;
    std::vector<std::unique_ptr<Painter>> painters_;  // (アドレスを変えない: スプライトの列が指す)
    platform::Gfx* gfx_ = nullptr;
    std::function<std::optional<std::string>(const AssetRef&)> asset_;
    bool playing_ = false;
    bool ran_ = false;
    double clock_ = 0;
    std::set<int> told_;
};

void Painter::Paint(ID2D1DeviceContext* dc, const space2d::ScreenRect& viewport, const space2d::Camera2D& camera) {
    if (owner) owner->PaintOne(dc, viewport, camera, player, entity);
}

}  // namespace

std::unique_ptr<game_x_2d::WorldDrawer2D> CreateParticleDraw2D() { return std::make_unique<ParticleDraw2D>(); }

bool ParticleCanvas2D::Ready(ID2D1DeviceContext* dc, platform::Gfx& gfx, uint32_t width, uint32_t height, float dpi) {
    if (generation_ != gfx.Generation()) {
        texture_.Reset(), target_.Reset(), bitmap_.Reset();  // (なくなったデバイスで作ったもの)
        generation_ = gfx.Generation();
        failed_ = false;
    }
    if (bitmap_ && width == width_ && height == height_ && dpi == dpi_) return true;
    if (failed_) return false;
    texture_.Reset(), target_.Reset(), bitmap_.Reset();
    ID3D11Device* device = gfx.D3D();
    D3D11_TEXTURE2D_DESC td{};
    td.Width = width;
    td.Height = height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;  // (Direct2D が乗算済みのアルファで読める形)
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    Microsoft::WRL::ComPtr<IDXGISurface> surface;
    const D2D1_BITMAP_PROPERTIES1 props =
        D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), dpi, dpi);
    if (!device || FAILED(device->CreateTexture2D(&td, nullptr, &texture_)) || FAILED(device->CreateRenderTargetView(texture_.Get(), nullptr, &target_)) ||
        FAILED(texture_.As(&surface)) || FAILED(dc->CreateBitmapFromDxgiSurface(surface.Get(), &props, &bitmap_))) {
        texture_.Reset(), target_.Reset(), bitmap_.Reset();
        log::Warn("2D のパーティクルの絵 ({} x {}) を作れないので、2D のパーティクルは出ません", width, height);
        failed_ = true;
        return false;
    }
    width_ = width;
    height_ = height;
    dpi_ = dpi;
    return true;
}

void ParticleCanvas2D::Paint(ID2D1DeviceContext* dc, platform::Gfx& gfx, const space2d::ScreenRect& viewport, const space2d::Camera2D& camera,
                             std::span<particles::EffectPlayer* const> players, const particles::EffectPlayer::ImageLookup& images) {
    ID3D11DeviceContext* ctx = gfx.D3DContext();
    if (!dc || !ctx || viewport.w < 1 || viewport.h < 1 || players.empty()) return;
    float dpiX = 96, dpiY = 96;
    dc->GetDpi(&dpiX, &dpiY);
    const float scale = dpiX / 96.f;
    const auto pixels = [&](float dips) { return static_cast<uint32_t>(std::clamp(std::round(dips * scale), 1.f, 16384.f)); };
    const uint32_t width = pixels(viewport.w), height = pixels(viewport.h);
    // ここまでの Direct2D の描画 (前に重ねたこの絵も) を先に GPU へ。そのあと Direct3D がこの絵に描く。
    dc->Flush();
    if (!Ready(dc, gfx, width, height, dpiX)) return;
    // 今の Direct3D の描き先と枠は、描いたあとで元に戻す (Direct2D は自分のものを自分で戻す)。
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> targetBefore;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> depthBefore;
    ctx->OMGetRenderTargets(1, &targetBefore, &depthBefore);
    UINT viewports = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT viewportsBefore[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
    ctx->RSGetViewports(&viewports, viewportsBefore);
    const float clear[4] = {0, 0, 0, 0};
    ctx->ClearRenderTargetView(target_.Get(), clear);
    ID3D11RenderTargetView* target = target_.Get();
    ctx->OMSetRenderTargets(1, &target, nullptr);  // (深度は無い: 2D の前後は列の順)
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
    ctx->RSSetViewports(1, &vp);
    const particles::ViewConstants view = ParticleView2D(camera, viewport);
    for (particles::EffectPlayer* p : players) {
        if (p) p->Draw(ctx, view, images);
    }
    ID3D11RenderTargetView* before = targetBefore.Get();
    ctx->OMSetRenderTargets(1, &before, depthBefore.Get());
    ctx->RSSetViewports(viewports, viewportsBefore);
    dc->DrawBitmap(bitmap_.Get(), D2D1::RectF(viewport.x, viewport.y, viewport.x + viewport.w, viewport.y + viewport.h), 1.f,
                   D2D1_INTERPOLATION_MODE_LINEAR, nullptr, nullptr);
}

}  // namespace rm::particles_x_2d
