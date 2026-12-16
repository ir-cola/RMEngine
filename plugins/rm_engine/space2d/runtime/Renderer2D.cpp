#include "rm_engine/space2d/runtime/Renderer2D.h"

#include "platform/Image.h"

#include <algorithm>

namespace rm::space2d {

namespace {

D2D1_COLOR_F ToD2D(Color c) { return {c.r, c.g, c.b, c.a}; }

// こちらの行列 (列ベクトル) を Direct2D の行列 (行ベクトル: p' = p * M) にしたもの。
D2D1_MATRIX_3X2_F ToD2D(const Mat3& m) { return D2D1::Matrix3x2F(m.a, m.b, m.c, m.d, m.tx, m.ty); }

bool IsWhite(Color c) { return c.r == 1.f && c.g == 1.f && c.b == 1.f; }

}  // namespace

ID2D1SolidColorBrush* Renderer2D::Brush(ID2D1DeviceContext* dc, Color c) {
    if (owner_ != dc) {
        brush_.Reset();
        tint_.Reset();
        dc3_.Reset();
        dc->QueryInterface(IID_PPV_ARGS(&dc3_));  // (無ければ束は描かない)
        owner_ = dc;
    }
    if (!brush_ && FAILED(dc->CreateSolidColorBrush(ToD2D(c), &brush_))) return nullptr;
    brush_->SetColor(ToD2D(c));
    return brush_.Get();
}

void Renderer2D::DrawLines(ID2D1DeviceContext* dc, const RenderFrame2D& f, std::span<const Line2D> lines) {
    for (const Line2D& l : lines) {
        const Vec2 a = ToScreen(f.camera, f.viewport, l.a), b = ToScreen(f.camera, f.viewport, l.b);
        if (ID2D1SolidColorBrush* br = Brush(dc, l.color)) dc->DrawLine({a.x, a.y}, {b.x, b.y}, br, l.width);
    }
}

void Renderer2D::DrawBatched(ID2D1DeviceContext* dc, const RenderFrame2D& f, std::span<const Line2D> lines) {
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    dc->GetFactory(&factory);
    if (!factory) return DrawLines(dc, f, lines);
    for (size_t first = 0; first < lines.size();) {
        size_t end = first + 1;
        while (end < lines.size() && lines[end].color == lines[first].color && lines[end].width == lines[first].width) ++end;
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
        ID2D1SolidColorBrush* br = Brush(dc, lines[first].color);
        if (br && SUCCEEDED(factory->CreatePathGeometry(&path)) && SUCCEEDED(path->Open(&sink))) {
            for (size_t k = first; k < end; ++k) {
                const Vec2 a = ToScreen(f.camera, f.viewport, lines[k].a), b = ToScreen(f.camera, f.viewport, lines[k].b);
                sink->BeginFigure({a.x, a.y}, D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine({b.x, b.y});
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
            }
            if (SUCCEEDED(sink->Close())) dc->DrawGeometry(path.Get(), br, lines[first].width);
        }
        first = end;
    }
}

void Renderer2D::DrawFills(ID2D1DeviceContext* dc, const RenderFrame2D& f) {
    if (f.fills.empty()) return;
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    dc->GetFactory(&factory);
    if (!factory) return;
    const D2D1_ANTIALIAS_MODE aa = dc->GetAntialiasMode();
    dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);  // (隣り合う多角形の境目に線が出ないように)
    for (size_t first = 0; first < f.fills.size();) {
        size_t end = first + 1;
        while (end < f.fills.size() && f.fills[end].color == f.fills[first].color) ++end;
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
        ID2D1SolidColorBrush* br = Brush(dc, f.fills[first].color);
        if (br && SUCCEEDED(factory->CreatePathGeometry(&path)) && SUCCEEDED(path->Open(&sink))) {
            sink->SetFillMode(D2D1_FILL_MODE_WINDING);
            for (size_t k = first; k < end; ++k) {
                const std::vector<Vec2>& pts = f.fills[k].points;
                if (pts.size() < 3) continue;
                const Vec2 a = ToScreen(f.camera, f.viewport, pts[0]);
                sink->BeginFigure({a.x, a.y}, D2D1_FIGURE_BEGIN_FILLED);
                for (size_t i = 1; i < pts.size(); ++i) {
                    const Vec2 p = ToScreen(f.camera, f.viewport, pts[i]);
                    sink->AddLine({p.x, p.y});
                }
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            }
            if (SUCCEEDED(sink->Close())) dc->FillGeometry(path.Get(), br);
        }
        first = end;
    }
    dc->SetAntialiasMode(aa);
}

void Renderer2D::DrawPolygon(ID2D1DeviceContext* dc, const Mat3& screen, const D2D1_MATRIX_3X2_F& old, const ScreenRect& viewport, const SpriteDraw& s) {
    if (s.polygon.size() < 3) return;
    // 囲む箱 (中心が原点・大きさ `size`) が画面の外なら描かない。
    const Mat3 box{s.size.x, 0, 0, s.size.y, -0.5f * s.size.x, -0.5f * s.size.y};
    if (!BoxOnScreen(screen * s.world * box, {1, 1}, viewport)) return;
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    dc->GetFactory(&factory);
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> path;
    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (!factory || FAILED(factory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink))) return;
    sink->BeginFigure({s.polygon[0].x, s.polygon[0].y}, D2D1_FIGURE_BEGIN_FILLED);
    for (size_t i = 1; i < s.polygon.size(); ++i) sink->AddLine({s.polygon[i].x, s.polygon[i].y});
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (FAILED(sink->Close())) return;
    dc->SetTransform(ToD2D(screen * s.world) * old);
    if (ID2D1SolidColorBrush* br = Brush(dc, s.color); br && s.color.a > 0) dc->FillGeometry(path.Get(), br);
    if (s.edgeWidth > 0 && s.edge.a > 0) {
        if (ID2D1SolidColorBrush* br = Brush(dc, s.edge)) dc->DrawGeometry(path.Get(), br, s.edgeWidth);
    }
}

void Renderer2D::Render(ID2D1DeviceContext* dc, const RenderFrame2D& f) {
    if (!dc || f.viewport.w <= 0 || f.viewport.h <= 0) return;
    D2D1_MATRIX_3X2_F old;
    dc->GetTransform(&old);
    if (f.clear.a <= 0) {
        // 別の絵の上に重ねる層: 塗るものはない
    } else if (ID2D1SolidColorBrush* br = Brush(dc, f.clear)) {
        dc->FillRectangle(D2D1::RectF(f.viewport.x, f.viewport.y, f.viewport.x + f.viewport.w, f.viewport.y + f.viewport.h), br);
    }
    DrawLines(dc, f, f.lines);

    const Mat3 screen = ScreenMatrix(f.camera, f.viewport);
    for (const SpriteDraw& s : f.sprites) {
        if (s.painter) {
            dc->SetTransform(old);
            s.painter->Paint(dc, f.viewport, f.camera);
            continue;
        }
        if (s.batch) {
            // 束: 四角は平面の単位で並んでいる。束の決まりで、描く間だけ角のぼかしを切る (ALIASED)。
            // 四角は自分の元の四角の外を読まない (CLAMP: 隣のタイルの色がにじまない)。
            Brush(dc, s.color);  // (dc3_ がこのコンテキストのものであることを確かめる)
            if (!dc3_ || !s.image) continue;
            dc->SetTransform(ToD2D(screen * s.world) * old);
            const D2D1_ANTIALIAS_MODE aa = dc->GetAntialiasMode();
            dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
            dc3_->DrawSpriteBatch(s.batch, s.image,
                                  s.crisp ? D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR : D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                                  D2D1_SPRITE_OPTIONS_CLAMP_TO_SOURCE_RECTANGLE);
            dc->SetAntialiasMode(aa);
            continue;
        }
        if (!s.polygon.empty()) {
            DrawPolygon(dc, screen, old, f.viewport, s);
            continue;
        }
        const float fx = s.flipX ? -1.f : 1.f, fy = s.flipY ? -1.f : 1.f;
        // 描くもの (画像の DIP のままか、単位の正方形) -> スプライト自身の空間:
        // 中心が原点、Y が上、幅 `size` 単位 (反転しているときは裏返す)。
        // 画像の一部 (アトラスのセル) は、画像の DIP の (0, 0) に描く (ピクセルは 1 インチ 96 でないこともある)。
        float w = 1, h = 1;
        D2D1_RECT_F source{};
        if (s.image) {
            const D2D1_SIZE_F dip = s.image->GetSize();
            const D2D1_SIZE_U px = s.image->GetPixelSize();
            const float kx = px.width > 0 ? dip.width / static_cast<float>(px.width) : 1.f;
            const float ky = px.height > 0 ? dip.height / static_cast<float>(px.height) : 1.f;
            const PixelRect part = s.part.w > 0 && s.part.h > 0 ? s.part : PixelRect{0, 0, px.width, px.height};
            source = D2D1::RectF(static_cast<float>(part.x) * kx, static_cast<float>(part.y) * ky, static_cast<float>(part.x + part.w) * kx,
                                 static_cast<float>(part.y + part.h) * ky);
            w = std::max(source.right - source.left, 1e-3f);
            h = std::max(source.bottom - source.top, 1e-3f);
        }
        const Mat3 own{s.size.x * fx / w, 0, 0, -s.size.y * fy / h, -0.5f * s.size.x * fx, 0.5f * s.size.y * fy};
        const Mat3 placed = screen * s.world * own;
        if (!BoxOnScreen(placed, {w, h}, f.viewport)) continue;  // 画面の外: 描かない (2026-12-03)
        dc->SetTransform(ToD2D(placed) * old);
        const D2D1_RECT_F rect = D2D1::RectF(0, 0, w, h);
        if (!s.image) {
            if (ID2D1SolidColorBrush* br = Brush(dc, s.color)) dc->FillRectangle(rect, br);
            continue;
        }
        const D2D1_INTERPOLATION_MODE mode = s.crisp ? D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR : D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC;
        if (IsWhite(s.color)) {
            dc->DrawBitmap(s.image, rect, s.color.a, mode, &source, nullptr);
            continue;
        }
        Brush(dc, s.color);  // (tint_ がこのコンテキストのものであることを確かめる)
        if (!tint_ && FAILED(dc->CreateEffect(CLSID_D2D1ColorMatrix, &tint_))) tint_.Reset();
        if (!tint_) {
            dc->DrawBitmap(s.image, rect, s.color.a, mode, &source, nullptr);
            continue;
        }
        // 行: 入力の r, g, b, a と 1。列: 出力。各色に色味をかける。
        const D2D1_MATRIX_5X4_F m = D2D1::Matrix5x4F(s.color.r, 0, 0, 0,  //
                                                     0, s.color.g, 0, 0,  //
                                                     0, 0, s.color.b, 0,  //
                                                     0, 0, 0, s.color.a,  //
                                                     0, 0, 0, 0);
        tint_->SetInput(0, s.image);
        tint_->SetValue(D2D1_COLORMATRIX_PROP_COLOR_MATRIX, m);
        Microsoft::WRL::ComPtr<ID2D1Image> out;
        tint_->GetOutput(&out);
        // エフェクトの出力は描く先の DPI で数える: source をそれに直し、その分を縮めて同じ大きさに描く
        const float k = platform::EffectInputScale(dc, s.image);
        const D2D1_RECT_F part{source.left * k, source.top * k, source.right * k, source.bottom * k};
        dc->SetTransform(D2D1::Matrix3x2F::Scale(1 / k, 1 / k) * ToD2D(placed) * old);
        const D2D1_POINT_2F at{0, 0};  // 部分の左上が (0, 0) に来る
        dc->DrawImage(out.Get(), &at, &part, mode);
        tint_->SetInput(0, nullptr);
    }
    dc->SetTransform(old);
    DrawFills(dc, f);
    DrawLines(dc, f, f.overlay);
    DrawBatched(dc, f, f.debug);
}

}  // namespace rm::space2d
