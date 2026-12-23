#include "rm_engine/game_production/runtime/ScreenFinish.h"

#include <d2d1_1helper.h>
#include <d2d1effects.h>

#include <algorithm>
#include <cmath>

namespace rm::game_production {

bool ScreenFinishDrawer::Draw(const ScreenDrawFrame& f, Color flash, const ColorMatrix3& matrix) {
    ID2D1DeviceContext* dc = f.dc;
    if (!dc || !(f.width > 0) || !(f.height > 0)) return false;
    if (owner_ != dc || generation_ != f.gfx.Generation()) {  // (デバイスが変わった: 作り直す)
        owner_ = dc;
        generation_ = f.gfx.Generation();
        brush_.Reset();
        copy_.Reset();
        matrix_.Reset();
    }
    // フラッシュ: 画面全体に色を重ねる (色の行列の前: 補正はフラッシュの色にも掛かる)。
    if (flash.a > 0) {
        const D2D1_COLOR_F c{flash.r, flash.g, flash.b, std::clamp(flash.a, 0.f, 1.f)};
        if (!brush_) dc->CreateSolidColorBrush(c, &brush_);
        if (brush_) {
            brush_->SetColor(c);
            dc->FillRectangle(D2D1::RectF(f.x, f.y, f.x + f.width, f.y + f.height), brush_.Get());
        }
    }
    if (IsIdentity(matrix)) return false;
    // 描き終えた画面の f の場所 (目標のピクセル) を写す。
    Com<ID2D1Image> image;
    dc->GetTarget(&image);
    Com<ID2D1Bitmap1> target;
    if (!image || FAILED(image.As(&target)) || !target) return false;
    D2D1_MATRIX_3X2_F old;
    dc->GetTransform(&old);
    float dpiX = 96, dpiY = 96;
    dc->GetDpi(&dpiX, &dpiY);
    const D2D1::Matrix3x2F& t = *D2D1::Matrix3x2F::ReinterpretBaseType(&old);
    const D2D1_POINT_2F a = t.TransformPoint({f.x, f.y});
    const D2D1_POINT_2F b = t.TransformPoint({f.x + f.width, f.y + f.height});
    const D2D1_SIZE_U full = target->GetPixelSize();
    const auto px = [](float v, float dpi, uint32_t most) {
        const float p = std::round(v * dpi / 96.f);
        return static_cast<uint32_t>(std::clamp(std::isfinite(p) ? p : 0.f, 0.f, static_cast<float>(most)));
    };
    const uint32_t l = px(std::min(a.x, b.x), dpiX, full.width), r = px(std::max(a.x, b.x), dpiX, full.width);
    const uint32_t top = px(std::min(a.y, b.y), dpiY, full.height), bottom = px(std::max(a.y, b.y), dpiY, full.height);
    if (r <= l || bottom <= top) return false;
    const D2D1_SIZE_U size{r - l, bottom - top};
    if (!copy_ || copy_->GetPixelSize().width != size.width || copy_->GetPixelSize().height != size.height) {
        copy_.Reset();
        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, target->GetPixelFormat(), dpiX, dpiY);
        if (FAILED(dc->CreateBitmap(size, nullptr, 0, props, &copy_))) return false;
    }
    dc->Flush();  // (ここまでに描いたものを、写す前に目標へ)
    const D2D1_POINT_2U to{0, 0};
    const D2D1_RECT_U from{l, top, r, bottom};
    if (FAILED(copy_->CopyFromBitmap(&to, target.Get(), &from))) return false;
    if (!matrix_ && FAILED(dc->CreateEffect(CLSID_D2D1ColorMatrix, &matrix_))) return false;
    // D2D の色の行列は 5×4 (行ベクトル × 行列): 出る r = in.r m11 + in.g m21 + in.b m31 …。ここの行列は列ベクトル用なので転置して入れる。
    const ColorMatrix3& m = matrix;
    const D2D1::Matrix5x4F d(m.m[0], m.m[3], m.m[6], 0,  //
                            m.m[1], m.m[4], m.m[7], 0,  //
                            m.m[2], m.m[5], m.m[8], 0,  //
                            0, 0, 0, 1,                 //
                            0, 0, 0, 0);
    matrix_->SetInput(0, copy_.Get());
    matrix_->SetValue(D2D1_COLORMATRIX_PROP_COLOR_MATRIX, d);
    matrix_->SetValue(D2D1_COLORMATRIX_PROP_CLAMP_OUTPUT, TRUE);
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    // (写した絵の DIP = 目標のピクセル × 96 / dpi: 写した所の左上へ、上書きで描く)
    dc->DrawImage(matrix_.Get(), D2D1::Point2F(static_cast<float>(l) * 96.f / dpiX, static_cast<float>(top) * 96.f / dpiY), D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR,
                  D2D1_COMPOSITE_MODE_SOURCE_COPY);
    dc->SetTransform(old);
    matrix_->SetInput(0, nullptr);
    return true;
}

}  // namespace rm::game_production
