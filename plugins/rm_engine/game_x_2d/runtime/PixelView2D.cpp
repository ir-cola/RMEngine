#include "rm_engine/game_x_2d/runtime/PixelView2D.h"

#include "rm_engine/game_production/runtime/GameDraw.h"

#include <cmath>

namespace rm::game_x_2d {

std::optional<PixelView2D> AskPixelView(const RuntimeRegistry* registry, const PixelView2DAsk& ask) {
    if (!registry) return std::nullopt;
    for (const auto& p : registry->Contributions<PixelView2DInfo>(kPixelView2DPoint)) {
        if (!p.item->make) continue;
        if (std::optional<PixelView2D> v = p.item->make(ask); v && v->width > 0 && v->height > 0 && v->dest.w > 0 && v->dest.h > 0) return v;
    }
    return std::nullopt;
}

void SnapDraws(std::span<space2d::SpriteDraw> draws, float snap) {
    if (!(snap > 0)) return;
    const auto offset = [snap](float v) { return std::round(v / snap) * snap - v; };
    for (space2d::SpriteDraw& d : draws) {
        if (d.painter) continue;
        // 箱の角: 束は物の原点 (束の中の四角はそこからの単位)、ほかは中心から大きさの半分戻った所。
        const Vec2 corner = d.batch ? Vec2{0, 0} : Vec2{-0.5f * d.size.x, -0.5f * d.size.y};
        const Vec2 at = space2d::TransformPoint(d.world, corner);
        d.world.tx += offset(at.x);
        d.world.ty += offset(at.y);
    }
}

ID2D1DeviceContext* PixelPass2D::Begin(ID2D1DeviceContext* main, int width, int height) {
    drawing_ = false;
    if (!main || width <= 0 || height <= 0) return nullptr;
    Microsoft::WRL::ComPtr<ID2D1Device> device;
    main->GetDevice(&device);
    if (!device) return nullptr;
    if (device != device_) {  // (GPU のデバイスが作り直された: 全部作り直す)
        device_ = device;
        aside_.Reset();
        bitmap_.Reset();
    }
    if (!aside_ && FAILED(device_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &aside_))) {
        aside_.Reset();
        return nullptr;
    }
    if (!bitmap_ || width != width_ || height != height_) {
        bitmap_.Reset();
        const D2D1_BITMAP_PROPERTIES1 props =
            D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
        if (FAILED(aside_->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(width), static_cast<UINT32>(height)), nullptr, 0, props, &bitmap_))) {
            bitmap_.Reset();
            return nullptr;
        }
        width_ = width, height_ = height;
    }
    aside_->SetTarget(bitmap_.Get());
    aside_->SetDpi(96, 96);  // (1 DIP = 小さな絵の 1 ピクセル)
    aside_->BeginDraw();
    aside_->SetTransform(D2D1::Matrix3x2F::Identity());
    drawing_ = true;
    return aside_.Get();
}

void PixelPass2D::End(ID2D1DeviceContext* main, const space2d::ScreenRect& area, const space2d::ScreenRect& dest) {
    if (!drawing_) return;
    drawing_ = false;
    aside_->EndDraw();
    aside_->SetTarget(nullptr);
    if (!main) return;
    game_production::FillSplitGaps(main, area.x, area.y, area.w, area.h);  // (広げた絵のまわりのふち: 黒)
    main->DrawBitmap(bitmap_.Get(), D2D1::RectF(dest.x, dest.y, dest.x + dest.w, dest.y + dest.h), 1.f, D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR,
                     nullptr);
}

float PixelsPerDip(ID2D1DeviceContext* dc) {
    if (!dc) return 1.f;
    float x = 96, y = 96;
    dc->GetDpi(&x, &y);
    return x > 0 ? x / 96.f : 1.f;
}

}  // namespace rm::game_x_2d
