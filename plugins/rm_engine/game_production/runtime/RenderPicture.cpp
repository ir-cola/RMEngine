#include "rm_engine/game_production/runtime/RenderPicture.h"

#include "base/Json.h"
#include "base/Log.h"

#include <dxgi.h>

#include <algorithm>
#include <cctype>
#include <format>

namespace rm::game_production {

std::optional<RenderPicture> ReadRenderPicture(std::string_view bytes, std::string* error, reflect::Unknowns* unknowns) {
    json::ParseError pe;
    const auto v = json::Parse(bytes, &pe);
    if (!v) {
        if (error) *error = std::format("JSON として読めません ({} 行目: {})", pe.line, pe.message);
        return std::nullopt;
    }
    if (!v->IsObject() || v->Get("kind").AsString() != kRenderPictureKind) {
        if (error) *error = "映す絵のファイルではありません";
        return std::nullopt;
    }
    RenderPicture p;
    reflect::Unknowns u;
    reflect::Load(p, *v, &u);
    p.width = std::clamp(p.width, 16, 4096);
    p.height = std::clamp(p.height, 16, 4096);
    if (unknowns) *unknowns = std::move(u);
    return p;
}

std::string WriteRenderPicture(const RenderPicture& picture, const reflect::Unknowns* unknowns) {
    RenderPicture out = picture;
    out.kind = kRenderPictureKind;
    return json::Write(reflect::Save(out, unknowns));
}

bool IsRenderPictureFile(std::string_view fileName) {
    const std::string_view ext = kRenderPictureExtension;
    if (fileName.size() < ext.size()) return false;
    const std::string_view tail = fileName.substr(fileName.size() - ext.size());
    return std::equal(tail.begin(), tail.end(), ext.begin(), [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
    });
}

void PictureTargets::BeginFrame(platform::Gfx& gfx, double now, double rereadSeconds) {
    ++frame_;
    now_ = now;
    reread_ = rereadSeconds;
    if (generation_ != gfx.Generation()) {
        generation_ = gfx.Generation();
        map_.clear();  // (もう無いデバイスの上に作った絵)
        aside_.Reset();
        asideDevice_.Reset();
    }
}

std::optional<RenderPicture> PictureTargets::SizeOf(const std::string& guid, const AssetBytes& asset) {
    if (guid.empty() || !asset) return std::nullopt;
    Entry& e = map_[guid];
    const bool stale = !e.size || (reread_ > 0 && now_ - e.readAt >= reread_);
    if (stale) {
        e.readAt = now_;
        std::string err;
        const auto bytes = asset(AssetRef{guid});
        auto read = bytes ? ReadRenderPicture(*bytes, &err) : std::nullopt;
        if (!read) {
            if (!e.told) log::Warn("映す絵を読めません ({}): {}", guid, bytes ? err : std::string("ありません"));
            e.told = true;
            e.size.reset();
            return std::nullopt;
        }
        e.told = false;
        e.size = read;
    }
    return e.size;
}

PictureTargets::Target* PictureTargets::Get(const std::string& guid, const AssetBytes& asset, platform::Gfx& gfx, ID2D1DeviceContext* dc) {
    const auto size = SizeOf(guid, asset);
    if (!size || !dc || !gfx.D3D()) return nullptr;
    Entry& e = map_[guid];
    Target& t = e.target;
    const uint32_t w = static_cast<uint32_t>(size->width), h = static_cast<uint32_t>(size->height);
    if (t.texture && t.bitmap && t.width == w && t.height == h) return &t;
    t = Target{};
    D3D11_TEXTURE2D_DESC td{};
    td.Width = w;
    td.Height = h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    Microsoft::WRL::ComPtr<IDXGISurface> surface;
    const D2D1_BITMAP_PROPERTIES1 props =
        D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96, 96);
    if (FAILED(gfx.D3D()->CreateTexture2D(&td, nullptr, &t.texture)) || FAILED(t.texture->QueryInterface(IID_PPV_ARGS(&surface))) ||
        FAILED(dc->CreateBitmapFromDxgiSurface(surface.Get(), &props, &t.bitmap))) {
        if (!e.told) log::Warn("映す絵 ({}) を GPU に作れません ({} x {})", guid, w, h);
        e.told = true;
        t = Target{};
        return nullptr;
    }
    // 最初は黒 (まだ誰も描いていない)。
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
    if (SUCCEEDED(gfx.D3D()->CreateRenderTargetView(t.texture.Get(), nullptr, &rtv))) {
        const float black[4] = {0, 0, 0, 1};
        gfx.D3DContext()->ClearRenderTargetView(rtv.Get(), black);
    }
    t.width = w;
    t.height = h;
    return &t;
}

ID2D1DeviceContext* PictureTargets::BeginDrawing(Target& target, ID2D1DeviceContext* dc) {
    if (!dc || !target.bitmap) return nullptr;
    Microsoft::WRL::ComPtr<ID2D1Device> device;
    dc->GetDevice(&device);
    if (!device) return nullptr;
    if (!aside_ || asideDevice_ != device) {
        aside_.Reset();
        asideDevice_ = device;
        if (FAILED(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &aside_))) {
            aside_.Reset();
            return nullptr;
        }
    }
    aside_->SetTarget(target.bitmap.Get());
    aside_->SetDpi(96, 96);
    aside_->BeginDraw();
    aside_->SetTransform(D2D1::Matrix3x2F::Identity());
    return aside_.Get();
}

void PictureTargets::EndDrawing(Target& target) {
    if (!aside_) return;
    aside_->EndDraw();
    aside_->SetTarget(nullptr);
    target.written = frame_;
}

PictureTargets::Target* PictureTargets::Find(std::string_view guid) {
    const auto it = map_.find(std::string(guid));
    return it != map_.end() && it->second.target.texture ? &it->second.target : nullptr;
}

}  // namespace rm::game_production
