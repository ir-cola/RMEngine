#include "rm_engine/game_production/runtime/TransitionDraw.h"

#include "base/Log.h"
#include "core/asset/BakedImage.h"
#include "platform/Image.h"

#include <d2d1effects.h>
#include <d2d1effects_2.h>  // (AlphaMask: Windows 8.1 から)

#include <algorithm>
#include <cmath>
#include <span>
#include <utility>

namespace rm::game_production {

namespace {

using D2D1::Matrix3x2F;

D2D1_MATRIX_3X2_F Then(const D2D1_MATRIX_3X2_F& first, const D2D1_MATRIX_3X2_F& second) {
    return *Matrix3x2F::ReinterpretBaseType(&first) * *Matrix3x2F::ReinterpretBaseType(&second);
}
float Clamp01(float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 1.f; }
D2D1_COLOR_F Curtain(const Color& c, float cover) { return {Clamp01(c.r), Clamp01(c.g), Clamp01(c.b), Clamp01(c.a) * Clamp01(cover)}; }

}  // namespace

void TransitionDrawer::Reset() {
    snapshot_.Reset();
    live_.Reset();
    snapSerial_ = 0;
    shards_.clear();
    shardShapes_.clear();
    shardSerial_ = 0;
    toldCopy_ = false;
}

bool TransitionDrawer::CopyArea(ID2D1DeviceContext* dc, const Area& area, Com<ID2D1Bitmap1>& into) {
    Com<ID2D1Image> image;
    dc->GetTarget(&image);
    Com<ID2D1Bitmap1> source;
    if (!image || FAILED(image.As(&source)) || !source) return false;
    D2D1_MATRIX_3X2_F m;
    dc->GetTransform(&m);
    float dpiX = 96, dpiY = 96;
    dc->GetDpi(&dpiX, &dpiY);
    const Matrix3x2F& t = *Matrix3x2F::ReinterpretBaseType(&m);
    const D2D1_POINT_2F a = t.TransformPoint({area.x, area.y});
    const D2D1_POINT_2F b = t.TransformPoint({area.x + area.w, area.y + area.h});
    const D2D1_SIZE_U full = source->GetPixelSize();
    const auto px = [](float v, float dpi, uint32_t most) {
        const float p = std::round(v * dpi / 96.f);
        return static_cast<uint32_t>(std::clamp(std::isfinite(p) ? p : 0.f, 0.f, static_cast<float>(most)));
    };
    const uint32_t l = px(std::min(a.x, b.x), dpiX, full.width), r = px(std::max(a.x, b.x), dpiX, full.width);
    const uint32_t top = px(std::min(a.y, b.y), dpiY, full.height), bottom = px(std::max(a.y, b.y), dpiY, full.height);
    if (r <= l || bottom <= top) return false;
    const D2D1_SIZE_U size{r - l, bottom - top};
    if (!into || into->GetPixelSize().width != size.width || into->GetPixelSize().height != size.height) {
        into.Reset();
        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, source->GetPixelFormat(), dpiX, dpiY);
        if (FAILED(dc->CreateBitmap(size, nullptr, 0, props, &into))) return false;
    }
    dc->Flush();  // (ここまでに描いたものを、写す前に目標へ)
    const D2D1_POINT_2U to{0, 0};
    const D2D1_RECT_U from{l, top, r, bottom};
    return SUCCEEDED(into->CopyFromBitmap(&to, source.Get(), &from));
}

ID2D1SolidColorBrush* TransitionDrawer::Brush(ID2D1DeviceContext* dc, D2D1_COLOR_F color) {
    if (!brush_ && FAILED(dc->CreateSolidColorBrush(color, &brush_))) return nullptr;
    brush_->SetColor(color);
    return brush_.Get();
}

TransitionDrawer::Com<ID2D1BitmapBrush1> TransitionDrawer::PictureBrush(ID2D1DeviceContext* dc, ID2D1Bitmap1* bitmap, const Area& area) {
    Com<ID2D1BitmapBrush1> brush;
    if (!bitmap) return brush;
    // 写した絵 (その DIP の大きさ) を、演出の場所 (0, 0)-(w, h) にちょうど重ねる。
    const D2D1_SIZE_F s = bitmap->GetSize();
    const D2D1_MATRIX_3X2_F fit = Matrix3x2F::Scale(s.width > 0 ? area.w / s.width : 1.f, s.height > 0 ? area.h / s.height : 1.f);
    if (FAILED(dc->CreateBitmapBrush(bitmap, D2D1::BitmapBrushProperties1(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_INTERPOLATION_MODE_LINEAR),
                                     D2D1::BrushProperties(1.f, fit), &brush))) {
        brush.Reset();
    }
    return brush;
}

TransitionDrawer::Com<ID2D1PathGeometry> TransitionDrawer::Shape(ID2D1Factory* factory, const Polygon& poly, const Polygon* hole) {
    Com<ID2D1PathGeometry> path;
    Com<ID2D1GeometrySink> sink;
    if (!factory || poly.size() < 3 || FAILED(factory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink))) return nullptr;
    sink->SetFillMode(D2D1_FILL_MODE_ALTERNATE);  // (穴: 外の形と穴の形を重ねると、穴が抜ける)
    const auto figure = [&](const Polygon& p) {
        if (p.size() < 3) return;
        sink->BeginFigure({p[0].x, p[0].y}, D2D1_FIGURE_BEGIN_FILLED);
        for (size_t i = 1; i < p.size(); ++i) sink->AddLine({p[i].x, p[i].y});
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    };
    figure(poly);
    if (hole) figure(*hole);
    if (FAILED(sink->Close())) return nullptr;
    return path;
}

ID2D1Bitmap* TransitionDrawer::RuleImage(const ScreenDrawFrame& f) {
    if (rule_ || ruleTried_) return rule_.Get();
    ruleTried_ = true;
    std::string why;
    const AssetRef ref{ruleId_};
    const auto bytes = f.asset && !ref.Empty() ? f.asset(ref) : std::nullopt;
    const auto baked = bytes ? asset::ReadBakedImage(*bytes, &why) : std::nullopt;
    if (baked) {
        const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(baked->picture.data()), baked->picture.size());
        const auto image = platform::DecodeImage(f.gfx.Wic(), data, platform::PixelOrder::PremultipliedBgra, {4096, 4096}, &why);
        if (image) rule_ = platform::BitmapFromImage(f.dc, *image);
    }
    if (!rule_) {
        log::Warn("シーンの切り替えの演出: 絵で切るの絵 ({}) を読めないので、クロスフェードで切り替えます{}", ref.Empty() ? std::string("未設定") : ref.guid,
                  why.empty() ? std::string() : ": " + why);
    }
    return rule_.Get();
}

void TransitionDrawer::DrawMosaic(ID2D1DeviceContext* dc, const Area& area, const D2D1_MATRIX_3X2_F& old, float cell) {
    if (!live_) return;
    if (!down_ && FAILED(dc->CreateEffect(CLSID_D2D1Scale, &down_))) down_.Reset();
    if (!up_ && FAILED(dc->CreateEffect(CLSID_D2D1Scale, &up_))) up_.Reset();
    if (!down_ || !up_) return;
    const D2D1_SIZE_F s = live_->GetSize();
    const float k = s.width > 0 ? s.width / area.w : 1.f;  // (演出の場所の DIP → 写した絵の DIP)
    const float c = std::max(cell * k, 1.f);
    // 縮めて (マス目の中を平均) から、一番近いピクセルで同じだけ広げる: マス目の色の四角になる。
    down_->SetInput(0, live_.Get());
    down_->SetValue(D2D1_SCALE_PROP_SCALE, D2D1::Vector2F(1 / c, 1 / c));
    down_->SetValue(D2D1_SCALE_PROP_INTERPOLATION_MODE, D2D1_SCALE_INTERPOLATION_MODE_MULTI_SAMPLE_LINEAR);
    down_->SetValue(D2D1_SCALE_PROP_BORDER_MODE, D2D1_BORDER_MODE_HARD);
    up_->SetInputEffect(0, down_.Get());
    up_->SetValue(D2D1_SCALE_PROP_SCALE, D2D1::Vector2F(c, c));
    up_->SetValue(D2D1_SCALE_PROP_INTERPOLATION_MODE, D2D1_SCALE_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    up_->SetValue(D2D1_SCALE_PROP_BORDER_MODE, D2D1_BORDER_MODE_HARD);
    dc->SetTransform(Then(Matrix3x2F::Scale(1 / k, 1 / k), Then(Matrix3x2F::Translation(area.x, area.y), old)));
    dc->DrawImage(up_.Get(), D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    down_->SetInput(0, nullptr);
}

void TransitionDrawer::DrawRule(ID2D1DeviceContext* dc, const ScreenDrawFrame& f, const Area& area, const D2D1_MATRIX_3X2_F& old, float amount,
                                float softness) {
    ID2D1Bitmap* rule = RuleImage(f);
    const D2D1_RECT_F all = D2D1::RectF(0, 0, area.w, area.h);
    if (!rule) {  // (絵が無い: 混ぜるだけ)
        dc->DrawBitmap(snapshot_.Get(), &all, 1 - amount, D2D1_INTERPOLATION_MODE_LINEAR, nullptr, nullptr);
        return;
    }
    if (!stretch_ && FAILED(dc->CreateEffect(CLSID_D2D12DAffineTransform, &stretch_))) stretch_.Reset();
    if (!luminance_ && FAILED(dc->CreateEffect(CLSID_D2D1ColorMatrix, &luminance_))) luminance_.Reset();
    if (!mask_ && FAILED(dc->CreateEffect(CLSID_D2D1AlphaMask, &mask_))) mask_.Reset();
    if (!stretch_ || !luminance_ || !mask_) {
        dc->DrawBitmap(snapshot_.Get(), &all, 1 - amount, D2D1_INTERPOLATION_MODE_LINEAR, nullptr, nullptr);
        return;
    }
    const D2D1_SIZE_F snap = snapshot_->GetSize();
    const D2D1_SIZE_F r = rule->GetSize();
    // 絵を写した画面の大きさに伸ばし、明るさを濃さに (TransitionShapes の RuleThreshold: 暗い所から先に次のシーン)、
    // その濃さで前の画面を描く。
    stretch_->SetInput(0, rule);
    stretch_->SetValue(D2D1_2DAFFINETRANSFORM_PROP_TRANSFORM_MATRIX,
                       D2D1_MATRIX_3X2_F(Matrix3x2F::Scale(r.width > 0 ? snap.width / r.width : 1.f, r.height > 0 ? snap.height / r.height : 1.f)));
    stretch_->SetValue(D2D1_2DAFFINETRANSFORM_PROP_BORDER_MODE, D2D1_BORDER_MODE_HARD);
    const RuleCut cut = RuleThreshold(amount, softness);
    // 出る濃さ = (0.2126 R + 0.7152 G + 0.0722 B) * scale + offset (0..1 に収める)。色は使わない。
    const D2D1_MATRIX_5X4_F m = D2D1::Matrix5x4F(0, 0, 0, 0.2126f * cut.scale,  //
                                                 0, 0, 0, 0.7152f * cut.scale,  //
                                                 0, 0, 0, 0.0722f * cut.scale,  //
                                                 0, 0, 0, 0,                    //
                                                 0, 0, 0, cut.offset);
    luminance_->SetInputEffect(0, stretch_.Get());
    luminance_->SetValue(D2D1_COLORMATRIX_PROP_COLOR_MATRIX, m);
    luminance_->SetValue(D2D1_COLORMATRIX_PROP_CLAMP_OUTPUT, TRUE);
    mask_->SetInput(0, snapshot_.Get());
    mask_->SetInputEffect(1, luminance_.Get());
    const float k = snap.width > 0 ? area.w / snap.width : 1.f;
    const float ky = snap.height > 0 ? area.h / snap.height : 1.f;
    dc->SetTransform(Then(Matrix3x2F::Scale(k, ky), Then(Matrix3x2F::Translation(area.x, area.y), old)));
    dc->DrawImage(mask_.Get(), D2D1_INTERPOLATION_MODE_LINEAR);
    mask_->SetInput(0, nullptr);
    stretch_->SetInput(0, nullptr);
}

void TransitionDrawer::DrawCrack(ID2D1DeviceContext* dc, const Area& area, const D2D1_MATRIX_3X2_F& old, const TransitionRun& run, float amount) {
    if (shardSerial_ != run.serial || shardW_ != area.w || shardH_ != area.h) {
        // 割れ方は演出ごとに 1 回 (run.seed から: 同じ演出の中ではどのフレームも同じ破片)。
        shardSerial_ = run.serial;
        shardW_ = area.w;
        shardH_ = area.h;
        shards_ = CrackShards(area.w, area.h, run.how.shardSize, run.seed);
        shardShapes_.clear();
        Com<ID2D1Factory> factory;
        dc->GetFactory(&factory);
        for (const Shard& s : shards_) shardShapes_.push_back(Shape(factory.Get(), s.points, nullptr));
    }
    const Com<ID2D1BitmapBrush1> picture = PictureBrush(dc, snapshot_.Get(), area);
    if (!picture) return;
    // 割れ目の線 (ガラスの縁のような明るい線。落ち始めると消えていく)。
    const float edge = std::max(0.f, 1 - amount * 3);
    for (size_t i = 0; i < shards_.size() && i < shardShapes_.size(); ++i) {
        if (!shardShapes_[i]) continue;
        const Shard& s = shards_[i];
        const ShardPose pose = PoseOf(s, amount, area.h);
        if (pose.offset.y > area.h + s.extent * 2 + 1) continue;  // (画面の下へ出きった)
        const D2D1_MATRIX_3X2_F moved = Then(Matrix3x2F::Rotation(pose.angle * 57.2957795f, {s.centre.x, s.centre.y}),
                                             Then(Matrix3x2F::Translation(pose.offset.x, pose.offset.y), Then(Matrix3x2F::Translation(area.x, area.y), old)));
        dc->SetTransform(moved);
        dc->FillGeometry(shardShapes_[i].Get(), picture.Get());
        if (edge > 0) {
            if (ID2D1SolidColorBrush* line = Brush(dc, {1, 1, 1, 0.55f * edge})) dc->DrawGeometry(shardShapes_[i].Get(), line, 1.f);
        }
    }
}

void TransitionDrawer::Draw(const ScreenDrawFrame& f, const TransitionRun& run) {
    ID2D1DeviceContext* dc = f.dc;
    if (!dc) return;
    if (f.gfx.Generation() != generation_ || dc != owner_) {
        // 新しいデバイス (GPU のリセット) か別の描く先: 前のデバイスで作ったものは使えない。
        generation_ = f.gfx.Generation();
        owner_ = dc;
        Reset();
        brush_.Reset();
        rule_.Reset();
        ruleTried_ = false;
        down_.Reset();
        up_.Reset();
        stretch_.Reset();
        luminance_.Reset();
        mask_.Reset();
    }
    const TransitionLook look = LookOf(run);
    if (!look.visible) {
        // (終わった: 写した絵を手放す)
        snapshot_.Reset();
        live_.Reset();
        shards_.clear();
        shardShapes_.clear();
        return;
    }
    const Area area{f.x, f.y, f.width, f.height};
    if (!(area.w > 0) || !(area.h > 0)) return;
    if (run.how.kind == TransitionKind::RuleImage && run.how.image.guid != ruleId_) {
        ruleId_ = run.how.image.guid;
        rule_.Reset();
        ruleTried_ = false;
    }
    if (look.capture) {
        // のぞく系の初め: 前の画面 (今描き終えたもの) を写しておく。次のフレームで切り替わり、これを削る・動かす・割る。
        if (snapSerial_ != run.serial) {
            if (CopyArea(dc, area, snapshot_)) {
                snapSerial_ = run.serial;
            } else if (!std::exchange(toldCopy_, true)) {
                log::Warn("シーンの切り替えの演出: 前の画面を写せないので、演出なしで切り替えます");
            }
        }
        return;
    }
    if (look.snapshot && (snapSerial_ != run.serial || !snapshot_)) return;  // (写せなかった: 次のシーンをそのまま見せる)
    // 動く絵 (スライド・モザイク) は今の画面も写す (UI まで描き終えたもの)。
    const TransitionKind kind = run.how.kind;
    if (kind == TransitionKind::Slide || (kind == TransitionKind::Mosaic && look.cover > 0)) {
        if (!CopyArea(dc, area, live_)) return;
    }
    D2D1_MATRIX_3X2_F old;
    dc->GetTransform(&old);
    dc->PushAxisAlignedClip(D2D1::RectF(area.x, area.y, area.x + area.w, area.y + area.h), D2D1_ANTIALIAS_MODE_ALIASED);
    dc->SetTransform(Then(Matrix3x2F::Translation(area.x, area.y), old));
    const D2D1_RECT_F all = D2D1::RectF(0, 0, area.w, area.h);
    Com<ID2D1Factory> factory;
    dc->GetFactory(&factory);
    switch (kind) {
        case TransitionKind::Cut: break;
        case TransitionKind::Fade:
            if (ID2D1SolidColorBrush* b = Brush(dc, Curtain(run.how.color, look.cover))) dc->FillRectangle(all, b);
            break;
        case TransitionKind::CrossFade:
            dc->DrawBitmap(snapshot_.Get(), &all, 1 - look.amount, D2D1_INTERPOLATION_MODE_LINEAR, nullptr, nullptr);
            break;
        case TransitionKind::Wipe: {
            if (look.snapshot) {
                // のぞく: 帯の後ろ (amount..1) に前の画面が残る。
                const Com<ID2D1PathGeometry> rest = Shape(factory.Get(), WipeBand(area.w, area.h, run.how.angle, look.amount, 1), nullptr);
                const Com<ID2D1BitmapBrush1> picture = PictureBrush(dc, snapshot_.Get(), area);
                if (rest && picture) dc->FillGeometry(rest.Get(), picture.Get());
            } else {
                // 幕: 前半は 0..cover を覆い、後半は 1-cover..1 (同じ向きへ流れ続ける)。
                const float lo = look.closing ? 0.f : 1 - look.cover, hi = look.closing ? look.cover : 1.f;
                const Com<ID2D1PathGeometry> band = Shape(factory.Get(), WipeBand(area.w, area.h, run.how.angle, lo, hi), nullptr);
                ID2D1SolidColorBrush* b = Brush(dc, Curtain(run.how.color, 1));
                if (band && b) dc->FillGeometry(band.Get(), b);
            }
            break;
        }
        case TransitionKind::Iris: {
            // 画面から真ん中の穴を抜いた形。幕: 穴がしぼんで閉じ、また開く。のぞく: 穴が開いて次のシーンが見える。
            const float scale = look.snapshot ? look.amount : 1 - look.cover;
            const Polygon screen{{0, 0}, {area.w, 0}, {area.w, area.h}, {0, area.h}};
            const Polygon hole = IrisHole(area.w, area.h, run.how.shape, scale);
            const Com<ID2D1PathGeometry> outside = Shape(factory.Get(), screen, scale > 0 ? &hole : nullptr);
            if (!outside) break;
            if (look.snapshot) {
                if (const Com<ID2D1BitmapBrush1> picture = PictureBrush(dc, snapshot_.Get(), area)) dc->FillGeometry(outside.Get(), picture.Get());
            } else if (ID2D1SolidColorBrush* b = Brush(dc, Curtain(run.how.color, 1))) {
                dc->FillGeometry(outside.Get(), b);
            }
            break;
        }
        case TransitionKind::Slide: {
            const Vec2 o = SlideOldOffset(run.how.direction, area.w, area.h, look.amount);
            const Vec2 n = SlideNextOffset(run.how.direction, area.w, area.h, look.amount);
            const D2D1_RECT_F was = D2D1::RectF(o.x, o.y, o.x + area.w, o.y + area.h);
            const D2D1_RECT_F next = D2D1::RectF(n.x, n.y, n.x + area.w, n.y + area.h);
            dc->DrawBitmap(live_.Get(), &next, 1.f, D2D1_INTERPOLATION_MODE_LINEAR, nullptr, nullptr);
            dc->DrawBitmap(snapshot_.Get(), &was, 1.f, D2D1_INTERPOLATION_MODE_LINEAR, nullptr, nullptr);
            break;
        }
        case TransitionKind::Mosaic: {
            const float biggest = run.how.cell * (f.screen.x > 0 ? area.w / f.screen.x : 1.f);
            const float cell = MosaicCell(biggest, look.cover);
            if (cell > 1.01f) DrawMosaic(dc, area, old, cell);
            break;
        }
        case TransitionKind::Crack: DrawCrack(dc, area, old, run, look.amount); break;
        case TransitionKind::RuleImage: DrawRule(dc, f, area, old, look.amount, run.how.softness); break;
    }
    dc->SetTransform(old);
    dc->PopAxisAlignedClip();
}

}  // namespace rm::game_production
