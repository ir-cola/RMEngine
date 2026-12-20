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
    if (b.kind != BrushKind::LassoFill) {
        const BrushTexture& tx = b.texture;
        if (b.kind == BrushKind::Paint && tx.grain != PaperGrain::None) {
            static constexpr paint::GrainKind kGrain[] = {paint::GrainKind::None, paint::GrainKind::Drawing, paint::GrainKind::Canvas,
                                                          paint::GrainKind::Watercolor, paint::GrainKind::Rough};
            t.grain = kGrain[std::clamp(static_cast<int>(tx.grain), 0, 4)];
            t.grainAmount = std::clamp(tx.grainStrength, 0, 100) / 100.f;
            t.grainScale = std::clamp(tx.grainScale, 25, 400) / 100.f;
        }
        if (b.kind == BrushKind::Paint && tx.spray) {
            t.sprayCount = std::clamp(tx.sprayCount, 1, 200);
            t.spraySize = std::clamp(tx.spraySize, 1, 100) / 100.f;
        }
    }
    return t;
}

const paint::Raster* BuiltinScatterImage(ScatterShape shape) {
    static std::unique_ptr<paint::Raster> made[8];
    paint::StampShape s;
    switch (shape) {
        case ScatterShape::Leaf: s = paint::StampShape::Leaf; break;
        case ScatterShape::Star: s = paint::StampShape::Star; break;
        case ScatterShape::Petal: s = paint::StampShape::Petal; break;
        case ScatterShape::Grass: s = paint::StampShape::Grass; break;
        case ScatterShape::Circle: s = paint::StampShape::Circle; break;
        case ScatterShape::Heart: s = paint::StampShape::Heart; break;
        default: return nullptr;
    }
    auto& slot = made[static_cast<int>(s)];
    if (!slot) slot = std::make_unique<paint::Raster>(paint::MakeStampShape(s, 128));
    return slot.get();
}

paint::ScatterStyle ScatterStyleOf(const Brush& b, uint32_t seed) {
    const BrushScatter& sc = b.scatter;
    paint::ScatterStyle s;
    s.count = std::clamp(sc.count, 1, 20);
    s.spread = std::clamp(sc.spread, 0, 400) / 100.f;
    s.sizeJitter = std::clamp(sc.sizeJitter, 0, 100) / 100.f;
    s.angleJitter = static_cast<float>(std::clamp(sc.angleJitter, 0, 180)) * std::numbers::pi_v<float> / 180.f;
    s.followLine = sc.followLine;
    s.hueJitter = std::clamp(sc.hueJitter, 0, 100) / 100.f;
    s.lightJitter = std::clamp(sc.lightJitter, 0, 100) / 100.f;
    s.seed = seed;
    return s;
}

bool MixingBrush(const Brush& b, bool erase, paint::MixMode* mode) {
    if (erase) return false;
    paint::MixMode m;
    switch (b.kind) {
        case BrushKind::Smudge: m = paint::MixMode::Smudge; break;
        case BrushKind::Blur: m = paint::MixMode::Blur; break;
        case BrushKind::Blend: m = paint::MixMode::Blend; break;
        case BrushKind::Paint:
            if (b.mix.pickup <= 0) return false;
            m = paint::MixMode::Pickup;
            break;
        default: return false;
    }
    if (mode) *mode = m;
    return true;
}

paint::StrokeShape StrokeShapeOf(const Brush& b) {
    paint::StrokeShape s;
    s.size = std::max(b.size, 1.f);
    s.pressureSize = b.pressure.size;
    s.pressureOpacity = b.pressure.opacity;
    s.minSize = std::clamp(b.pressure.minSize, 0, 100) / 100.f;
    s.spacing = std::clamp(b.spacing, 1, 200) / 100.f;
    return s;
}

void BrushStroke::Begin(const Brush& b, paint::MaskedPaint& painter, paint::Raster* target, paint::MaskedPaint::Paint how, float stringScale,
                        uint32_t seed, const paint::Raster* scatterImage) {
    painter_ = &painter;
    lasso_ = b.kind == BrushKind::LassoFill;
    lassoPoints_.clear();
    shape_ = StrokeShapeOf(b);
    style_ = TipStyleOf(b, seed);
    if (style_.Plain()) {
        tip_ = std::make_unique<paint::RoundTip>(style_.hardness);
    } else {
        tip_ = std::make_unique<paint::FormTip>(style_);
    }
    // 混ぜる筆: 1 押しの強さは、1 回なぞったとき「不透明度」(色を拾うは x 濃度) になるように (濃度と同じ式)。
    // 散布: 形の絵を筆の太さに合わせて縮めておく (大きく縮めて読むとちらつくので)。
    scatter_ = b.kind == BrushKind::Paint && b.scatter.shape != ScatterShape::None;
    stamp_ = {};
    if (scatter_) {
        const paint::Raster* src = b.scatter.shape == ScatterShape::Image ? scatterImage : BuiltinScatterImage(b.scatter.shape);
        if (src && !src->Empty()) stamp_ = paint::ShrinkToFit(*src, std::max(8, static_cast<int>(std::ceil(b.size * 1.5f))));
        scatterStyle_ = ScatterStyleOf(b, seed);
        stampImageColor_ = b.scatter.shape == ScatterShape::Image && b.scatter.color == ScatterColor::Image;
        color_ = how.color;
    }
    paint::MixMode mode = paint::MixMode::Smudge;
    mixing_ = !scatter_ && MixingBrush(b, how.erase, &mode);
    mix_ = {};
    mix_.mode = mode;
    if (mixing_) {
        const float strength = std::clamp(b.opacity, 1, 100) / 100.f;
        switch (mode) {
            case paint::MixMode::Smudge: mix_.amount = strength; break;  // (指先は 1 押しごとに引きずる量)
            case paint::MixMode::Pickup:
                mix_.amount = paint::DabFlow(strength * std::clamp(b.density, 1, 100) / 100.f, shape_.spacing);
                mix_.pickup = paint::DabFlow(std::clamp(b.mix.pickup, 0, 100) / 100.f, shape_.spacing);
                break;
            default: mix_.amount = paint::DabFlow(strength, shape_.spacing); break;
        }
    }
    buildUp_ = b.kind == BrushKind::Paint && b.buildUp;
    hasLastDab_ = false;
    holdTime_ = 0;
    how.flow = lasso_ ? 1.f : paint::DabFlow(std::clamp(b.density, 1, 100) / 100.f, shape_.spacing);
    if (b.kind == BrushKind::Paint && !how.erase) {
        how.underMix = std::clamp(b.mix.underMix, 0, 100) / 100.f;
        how.wetEdge = std::clamp(b.mix.wetEdge, 0, 100) / 100.f;
        how.wetEdgeWidth = std::clamp(static_cast<int>(std::lround(b.size * 0.12f)), 1, 12);
    }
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
        for (const paint::Dab& d : dabs_) StampDab(d);
    }
}

void BrushStroke::StampDab(const paint::Dab& d) {
    lastDab_ = d;
    hasLastDab_ = true;
    if (scatter_) {
        if (stamp_.Empty()) return;
        for (int i = 0; i < scatterStyle_.count; ++i) painter_->StampImage(stamp_, paint::ScatterStamp(scatterStyle_, d, color_, i), stampImageColor_);
        return;
    }
    if (!mixing_) {
        tip_->Stamp(*painter_, d);
        return;
    }
    if (style_.sprayCount > 0) {
        for (int i = 0; i < style_.sprayCount; ++i) painter_->MixDab(paint::SprayDot(style_, d, i), mix_);
    } else {
        painter_->MixDab(paint::DabFormOf(style_, d), mix_);
    }
}

void BrushStroke::Hold(float seconds) {
    if (!painter_ || !buildUp_ || !hasLastDab_ || lasso_) return;
    holdTime_ = std::min(holdTime_ + std::max(seconds, 0.f), kBuildUpInterval * 8.f);  // (止まっていたフレームの分を一度に押しすぎない)
    while (holdTime_ >= kBuildUpInterval) {
        holdTime_ -= kBuildUpInterval;
        paint::Dab d = lastDab_;
        d.index += 7919;  // (散らす粒は押すたびに別の所へ)
        StampDab(d);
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
            mix_.started = false;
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

void RenderBrushPreview(const Brush& b, paint::Raster& out, paint::Rgba8 color, const paint::Raster* scatterImage) {
    out.Fill({});
    const float w = static_cast<float>(out.Width()), h = static_cast<float>(out.Height());
    if (w < 8 || h < 4) return;
    if (MixingBrush(b, false)) {
        // 混ぜる筆は混ぜる物が要る: 濃い帯と薄い帯を交互に敷いてから、その上をなぞる。
        const int band = std::max(out.Width() / 6, 2);
        for (int y = 0; y < out.Height(); ++y) {
            for (int x = 0; x < out.Width(); ++x) out.Set(x, y, {color.r, color.g, color.b, static_cast<uint8_t>((x / band) % 2 ? 60 : 255)});
        }
    }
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
    stroke.Begin(look, painter, &out, how, 1.f, 12345u, scatterImage);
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
