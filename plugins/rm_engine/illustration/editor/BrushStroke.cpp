#include "rm_engine/illustration/editor/BrushStroke.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rm::illustration {

paint::TipStyle TipStyleOf(const Brush& b, uint32_t seed) {
    paint::TipStyle t;
    t.hardness = std::clamp(b.hardness, 0, 100) / 100.f;
    if (b.tip == TipShape::Flat) {
        t.roundness = std::clamp(b.roundness, 5, 100) / 100.f;
        t.angle = static_cast<float>(std::clamp(b.angle, 0, 180)) * std::numbers::pi_v<float> / 180.f;
    }
    t.dry = std::clamp(b.dry, 0, 100) / 100.f;
    t.seed = seed;
    return t;
}

paint::StrokeShape StrokeShapeOf(const Brush& b) {
    paint::StrokeShape s;
    s.size = std::max(b.size, 1.f);
    s.pressureSize = b.pressure.size;
    s.pressureOpacity = b.pressure.opacity;
    s.minSize = std::clamp(b.pressure.minSize, 0, 100) / 100.f;
    return s;
}

void BrushStroke::Begin(const Brush& b, paint::MaskedPaint& painter, paint::Raster* target, paint::MaskedPaint::Paint how, float stringScale,
                        uint32_t seed) {
    painter_ = &painter;
    lasso_ = b.kind == BrushKind::LassoFill;
    lassoPoints_.clear();
    shape_ = StrokeShapeOf(b);
    const paint::TipStyle style = TipStyleOf(b, seed);
    if (style.roundness >= 1.f && style.dry <= 0.f) {
        tip_ = std::make_unique<paint::RoundTip>(style.hardness);
    } else {
        tip_ = std::make_unique<paint::FormTip>(style);
    }
    how.flow = lasso_ ? 1.f : paint::DabFlow(std::clamp(b.density, 1, 100) / 100.f, shape_.spacing);
    painter.Begin(target, how);
    // 線の補正: 紐 → 手ぶれ補正 → 入り抜き (StrokeFilters.h)。囲んで塗るに入り抜きは効かない (太さが無い)。
    const LineCorrection& lc = b.correction;
    auto chain = std::make_unique<paint::FilterChain>();
    string_ = nullptr;
    if (lc.useString) {
        auto pull = std::make_unique<paint::StringFilter>(std::max(lc.stringLength, 1.f) * stringScale);
        string_ = pull.get();
        chain->Push(std::move(pull));
    }
    if (lc.stabilizer > 0) chain->Push(std::make_unique<paint::StabilizerFilter>(lc.stabilizer));
    if (lc.taper && !lasso_) chain->Push(std::make_unique<paint::TaperFilter>(std::max(lc.taperLength, 1.f)));
    filter_ = std::move(chain);
    afterSmooth_ = lasso_ ? 0 : lc.afterSmooth;
    stroke_.clear();
    filter_->Begin();
    smoother_.Begin();
    spacer_.Begin(shape_);
}

void BrushStroke::Add(const paint::StrokePoint& p) {
    if (!painter_) return;
    filtered_.clear();
    filter_->Add(p, filtered_);
    StampFiltered();
}

void BrushStroke::StampFiltered() {
    if (lasso_) {
        for (const paint::StrokePoint& q : filtered_) {
            const size_t n = lassoPoints_.size();
            if (n >= 2 && std::hypot(q.x - lassoPoints_[n - 2], q.y - lassoPoints_[n - 1]) < 1.f) continue;
            lassoPoints_.insert(lassoPoints_.end(), {q.x, q.y});
        }
        return;
    }
    if (afterSmooth_ > 0) stroke_.insert(stroke_.end(), filtered_.begin(), filtered_.end());  // (後補正で描き直す)
    for (const paint::StrokePoint& q : filtered_) {
        smoothed_.clear();
        smoother_.Add(q, smoothed_);
        StampSmoothed();
    }
}

void BrushStroke::StampSmoothed() {
    for (const paint::StrokePoint& q : smoothed_) {
        dabs_.clear();
        spacer_.Add(q, dabs_);
        for (const paint::Dab& d : dabs_) tip_->Stamp(*painter_, d);
    }
}

void BrushStroke::Finish() {
    if (!painter_) return;
    filtered_.clear();
    filter_->Finish(filtered_);
    StampFiltered();
    if (lasso_) {
        if (lassoPoints_.size() >= 6) painter_->FillPolygon(lassoPoints_);
    } else {
        smoothed_.clear();
        smoother_.Finish(smoothed_);
        StampSmoothed();
        if (afterSmooth_ > 0 && stroke_.size() >= 3) {
            // 後補正: 描いた線を消し、線全体をなめらかにした点で描き直す。
            painter_->Reset();
            smoother_.Begin();
            spacer_.Begin(shape_);
            for (const paint::StrokePoint& q : paint::SmoothStroke(stroke_, afterSmooth_)) {
                smoothed_.clear();
                smoother_.Add(q, smoothed_);
                StampSmoothed();
            }
            smoothed_.clear();
            smoother_.Finish(smoothed_);
            StampSmoothed();
        }
    }
    stroke_.clear();
    string_ = nullptr;
    painter_ = nullptr;
}

void RenderBrushPreview(const Brush& b, paint::Raster& out, paint::Rgba8 color) {
    out.Fill({});
    const float w = static_cast<float>(out.Width()), h = static_cast<float>(out.Height());
    if (w < 8 || h < 4) return;
    Brush look = b;
    // 見本の高さに収める (太い筆も形が分かるように)・紐と後補正は見本では使わない (点は決まっている)。
    look.size = std::clamp(b.size, 2.f, h * 0.6f);
    look.correction.useString = false;
    look.correction.afterSmooth = 0;
    look.correction.stabilizer = 0;
    look.correction.taperLength = std::min(b.correction.taperLength, w * 0.3f);
    paint::MaskedPaint painter;
    BrushStroke stroke;
    paint::MaskedPaint::Paint how;
    how.color = color;
    how.opacity = std::clamp(b.opacity, 1, 100) / 100.f;
    stroke.Begin(look, painter, &out, how, 1.f, 12345u);
    const float pad = std::min(look.size * 0.5f + 3.f, w * 0.2f);
    if (look.kind == BrushKind::LassoFill) {
        // 丸い形をなぞって囲む。
        const float cx = w * 0.5f, cy = h * 0.5f, rx = w * 0.35f, ry = h * 0.36f;
        for (int i = 0; i <= 48; ++i) {
            const float t = static_cast<float>(i) / 48.f * 2.f * std::numbers::pi_v<float>;
            stroke.Add({cx + rx * std::cos(t), cy + ry * std::sin(t) * (1.f + 0.2f * std::sin(3.f * t)), 1.f});
        }
    } else {
        constexpr int kSteps = 64;
        for (int i = 0; i <= kSteps; ++i) {
            const float t = static_cast<float>(i) / kSteps;
            const float x = pad + (w - 2.f * pad) * t;
            const float y = h * 0.5f + (h * 0.5f - pad * 0.6f) * 0.55f * std::sin(t * 2.f * std::numbers::pi_v<float>);
            const float pressure = std::sin(t * std::numbers::pi_v<float>);  // 弱 → 強 → 弱
            const float speed = paint::kDryFast * (0.4f + 1.2f * t);           // (後ろほど速い: かすれが見える)
            stroke.Add({x, y, std::max(pressure, 0.05f), 1.f, speed});
        }
    }
    stroke.Finish();
    (void)painter.End();
}

}  // namespace rm::illustration
