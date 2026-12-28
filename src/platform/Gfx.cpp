#include "platform/Gfx.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "platform/Image.h"

#include <dxgi1_6.h>

using Microsoft::WRL::ComPtr;

namespace rm::platform {

namespace {

// 描く GPU: 高性能なもの。ノート PC の多くは内蔵の GPU (Intel など) と別の GPU (NVIDIA など) を持ち、画面は
// 内蔵のほうにつながっている。アダプターを言わずにデバイスを作ると、画面のつながった内蔵の GPU で描く
// (2026-12-03: RTX 4060 があるのに Intel UHD で描き、Play が重かった)。Windows 10 1803 より前
// (IDXGIFactory6 が無い) や、ソフトウェアのアダプターしか無いときは null: いつもの (画面のつながった) GPU。
ComPtr<IDXGIAdapter1> HighPerformanceAdapter() {
    ComPtr<IDXGIFactory1> factory;
    ComPtr<IDXGIFactory6> factory6;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || FAILED(factory.As(&factory6))) return nullptr;
    ComPtr<IDXGIAdapter1> adapter;
    if (FAILED(factory6->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)))) return nullptr;
    DXGI_ADAPTER_DESC1 desc{};
    if (FAILED(adapter->GetDesc1(&desc)) || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) return nullptr;
    return adapter;
}

}  // namespace

bool Gfx::CreateDevices() {
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                        D3D_FEATURE_LEVEL_10_0};
    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;  // Direct2D に必要
    const ComPtr<IDXGIAdapter1> fast = HighPerformanceAdapter();
    auto create = [&](D3D_DRIVER_TYPE type, UINT f) {
        d3d_.Reset();
        d3dContext_.Reset();
        // (アダプターを言うときは、ドライバーの種類は UNKNOWN。だめなら、いつもの GPU でもう一度)
        HRESULT made = E_FAIL;
        if (fast && type == D3D_DRIVER_TYPE_HARDWARE) {
            made = D3D11CreateDevice(fast.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, f, levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
                                     &d3d_, nullptr, &d3dContext_);
        }
        if (FAILED(made)) {
            made = D3D11CreateDevice(nullptr, type, nullptr, f, levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION, &d3d_, nullptr,
                                     &d3dContext_);
        }
        return made;
    };
    HRESULT hr = E_FAIL;
#ifdef _DEBUG
    // SDK のレイヤーが無いと失敗する。Debug でも VIDEO_SUPPORT を先に試す (無いと UI の動画だけ Release と違う道を通る)。
    hr = create(D3D_DRIVER_TYPE_HARDWARE, flags | D3D11_CREATE_DEVICE_DEBUG | D3D11_CREATE_DEVICE_VIDEO_SUPPORT);
    if (FAILED(hr)) hr = create(D3D_DRIVER_TYPE_HARDWARE, flags | D3D11_CREATE_DEVICE_DEBUG);
#endif
    // (VIDEO_SUPPORT: UI の動画を GPU でデコードする - Media Engine の DXVA。これが無いのは、ドライバーが
    // そのデバイスを作れないとき)
    if (FAILED(hr)) hr = create(D3D_DRIVER_TYPE_HARDWARE, flags | D3D11_CREATE_DEVICE_VIDEO_SUPPORT);
    if (FAILED(hr)) hr = create(D3D_DRIVER_TYPE_HARDWARE, flags);
    if (FAILED(hr)) {
        log::Warn("ハードウェアの Direct3D 11 を作れませんでした (0x{:08X})。WARP (ソフトウェア) で続けます", static_cast<uint32_t>(hr));
        hr = create(D3D_DRIVER_TYPE_WARP, flags);
    }
    if (FAILED(hr)) {
        log::Error("Direct3D 11 のデバイスを作れませんでした (0x{:08X})", static_cast<uint32_t>(hr));
        return false;
    }

    ComPtr<IDXGIDevice1> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(d3d_.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(&adapter)) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory_)))) {
        log::Error("DXGI の初期化に失敗しました");
        return false;
    }
    if (DXGI_ADAPTER_DESC desc{}; SUCCEEDED(adapter->GetDesc(&desc))) {
        gpuName_ = WideToUtf8(desc.Description);
        log::Info("描く GPU: {}", gpuName_);
    }

    if (FAILED(d2dFactory_->CreateDevice(dxgiDevice.Get(), &d2dDevice_))) {
        log::Error("Direct2D のデバイスを作れませんでした");
        return false;
    }
    ++generation_;
    return true;
}

bool Gfx::Lost() const { return LostReason() != S_OK; }

HRESULT Gfx::LostReason() const {
    if (!d3d_) return DXGI_ERROR_DEVICE_REMOVED;
    const HRESULT hr = d3d_->GetDeviceRemovedReason();
    if (hr != S_OK) return hr;
    return markedLost_ ? DXGI_ERROR_DEVICE_REMOVED : S_OK;
}

bool Gfx::Recreate() {
    // 古いデバイスは先に外す: それをまだ持っているオブジェクトは生き続けるが、新しいものは作らない。
    ComPtr<ID3D11Device> oldD3d = d3d_;
    ComPtr<ID3D11DeviceContext> oldContext = d3dContext_;
    ComPtr<IDXGIFactory2> oldDxgi = dxgiFactory_;
    ComPtr<ID2D1Device> oldD2d = d2dDevice_;
    if (d3dContext_) {
        d3dContext_->ClearState();
        d3dContext_->Flush();
    }
    d2dDevice_.Reset();
    dxgiFactory_.Reset();
    if (!CreateDevices()) {
        d3d_ = oldD3d;  // 何も変えなかった: あとでもう一度やる
        d3dContext_ = oldContext;
        dxgiFactory_ = oldDxgi;
        d2dDevice_ = oldD2d;
        return false;
    }
    markedLost_ = false;
    log::Info("GPU のデバイスを作り直しました (作り直し {} 回目)", generation_ - 1);
    return true;
}

bool Gfx::Init() {
    D2D1_FACTORY_OPTIONS opts{};
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, opts, d2dFactory_.GetAddressOf()))) {
        log::Error("Direct2D の初期化に失敗しました");
        return false;
    }
    if (!CreateDevices()) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf())))) {
        log::Error("DirectWrite の初期化に失敗しました");
        return false;
    }
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_)))) {
        log::Error("WIC の初期化に失敗しました");
        return false;
    }
    log::Info("グラフィックスを初期化しました");
    return true;
}

// ---------------------------------------------------------------------------

bool SwapTarget::Create(Gfx& gfx, HWND hwnd, float dpi) {
    dpi_ = dpi;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    width_ = static_cast<UINT>(std::max<LONG>(1, rc.right - rc.left));
    height_ = static_cast<UINT>(std::max<LONG>(1, rc.bottom - rc.top));

    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Width = width_;
    d.Height = height_;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.Scaling = DXGI_SCALING_NONE;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    HRESULT hr = gfx.Dxgi()->CreateSwapChainForHwnd(gfx.D3D(), hwnd, &d, nullptr, nullptr, &swap_);
    if (FAILED(hr)) {
        log::Error("スワップチェーンを作れませんでした (0x{:08X})", static_cast<uint32_t>(hr));
        return false;
    }
    gfx.Dxgi()->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    generation_ = gfx.Generation();
    hr = gfx.D2D()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc_);
    if (FAILED(hr)) {
        log::Error("Direct2D のデバイスコンテキストを作れませんでした (0x{:08X})", static_cast<uint32_t>(hr));
        return false;
    }
    return CreateTargetBitmap();
}

void SwapTarget::Reset() {
    // Direct3D はオブジェクトを遅れて壊す: スワップチェーンが本当に消える (ウィンドウが新しいものに
    // 使えるようになる - ウィンドウには同時に 1 つだけ) のは、そのデバイスのコンテキストを flush した後だけ。
    ComPtr<ID3D11Device> device;
    if (swap_) swap_->GetDevice(IID_PPV_ARGS(&device));
    if (dc_) dc_->SetTarget(nullptr);
    target_.Reset();
    dc_.Reset();
    swap_.Reset();
    generation_ = 0;
    if (device) {
        ComPtr<ID3D11DeviceContext> ctx;
        device->GetImmediateContext(&ctx);
        if (ctx) ctx->Flush();
    }
}

bool SwapTarget::CreateTargetBitmap() {
    ComPtr<IDXGISurface> surface;
    if (FAILED(swap_->GetBuffer(0, IID_PPV_ARGS(&surface)))) return false;
    const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), dpi_, dpi_);
    if (FAILED(dc_->CreateBitmapFromDxgiSurface(surface.Get(), &props, &target_))) {
        log::Error("描画先のビットマップを作れませんでした");
        return false;
    }
    dc_->SetTarget(target_.Get());
    dc_->SetDpi(dpi_, dpi_);
    return true;
}

void SwapTarget::Resize(UINT width, UINT height) {
    if (!swap_ || width == 0 || height == 0) return;
    if (width == width_ && height == height_) return;
    dc_->SetTarget(nullptr);
    target_.Reset();  // ResizeBuffers の前に、バックバッファへの参照を全部消さなければならない
    const HRESULT hr = swap_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(hr)) {
        log::Error("スワップチェーンの大きさを変えられませんでした (0x{:08X})", static_cast<uint32_t>(hr));
        // 描画先を外したままにしない: 前の大きさのバッファーへつなぎ直す (つなげなければ、描いても
        // 何も出ないだけ。デバイスを失っていたときは Present が知らせる)。
        CreateTargetBitmap();
        return;
    }
    width_ = width;
    height_ = height;
    CreateTargetBitmap();
}

void SwapTarget::SetDpi(float dpi) {
    dpi_ = dpi;
    if (dc_) dc_->SetDpi(dpi, dpi);
}

bool SwapTarget::ReadBack(ID3D11Device* device, ID3D11DeviceContext* context, Image& out) const {
    ComPtr<ID3D11Texture2D> back, staging;
    if (!swap_ || FAILED(swap_->GetBuffer(0, IID_PPV_ARGS(&back)))) return false;
    D3D11_TEXTURE2D_DESC td{};
    back->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    td.MiscFlags = 0;
    if (FAILED(device->CreateTexture2D(&td, nullptr, &staging))) return false;
    context->CopyResource(staging.Get(), back.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return false;
    out.width = td.Width;
    out.height = td.Height;
    out.pixels.resize(static_cast<size_t>(td.Width) * td.Height * 4);
    for (UINT y = 0; y < td.Height; ++y) {
        std::memcpy(&out.pixels[static_cast<size_t>(y) * td.Width * 4], static_cast<const uint8_t*>(map.pData) + static_cast<size_t>(y) * map.RowPitch,
                    static_cast<size_t>(td.Width) * 4);
    }
    context->Unmap(staging.Get(), 0);
    return true;
}

bool SwapTarget::Present(UINT syncInterval) {
    if (!swap_) return false;
    const HRESULT hr = swap_->Present(syncInterval, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        log::Error("GPU のデバイスが失われました (0x{:08X})", static_cast<uint32_t>(hr));
        return false;
    }
    return SUCCEEDED(hr);
}

// ---------------------------------------------------------------------------

std::span<const uint8_t> ResourceBytes(int id) {
    HMODULE mod = GetModuleHandleW(nullptr);
    HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    if (!res) return {};
    HGLOBAL mem = LoadResource(mod, res);
    if (!mem) return {};
    const void* p = LockResource(mem);
    const DWORD size = SizeofResource(mod, res);
    if (!p || size == 0) return {};
    return {static_cast<const uint8_t*>(p), size};
}

ComPtr<ID2D1Bitmap> LoadBitmapFromMemory(Gfx& gfx, ID2D1DeviceContext* dc, std::span<const uint8_t> data, UINT maxWidth,
                                         std::string* error) {
    // 画像をデコードする唯一の道 (platform/Image: WIC)。そのあと Direct2D のビットマップにする。
    std::string why;
    std::optional<Image> image;
    if (!dc) {
        why = "画像を読む準備ができていません";
    } else {
        image = DecodeImage(gfx.Wic(), data, PixelOrder::PremultipliedBgra, {maxWidth, 0}, &why);
    }
    ComPtr<ID2D1Bitmap> bmp = image ? BitmapFromImage(dc, *image) : nullptr;
    if (image && !bmp) why = "画像を変換できませんでした";
    if (!bmp) {
        if (error) {
            *error = why;
        } else {
            log::Warn("画像を読めませんでした: {}", why);
        }
    }
    return bmp;
}

}  // namespace rm::platform
