#pragma once
// 筆で引く 1 本 (Brushes.h の Brush で、ペンの点から絵に描くまで)。キャンバスで描くのと、筆の一覧の線の見本が使う
// (1 つのものを描くコードは 1 本: 憲法 3)。流れは docs/PAINT.md 7 章:
//   点 → 線の補正 (紐・手ぶれ補正・入り抜き) → 曲線で埋める → 間隔ごとの 1 押し → 筆先 (丸 / 形のある) → MaskedPaint
// 「囲んで塗る」の筆は、なぞった点を集め、離したときに中を塗る。混ぜる筆 (指先・ぼかす・色を混ぜる・色を拾う) は
// マスクを通さず 1 押しごとに絵を直に混ぜる (MaskedPaint::MixDab)。

#include "core/paint/Raster.h"
#include "core/paint/Stroke.h"
#include "core/paint/StrokeFilters.h"
#include "rm_engine/illustration/editor/Brushes.h"

#include <memory>
#include <vector>

namespace rm::illustration {

// 筆の筆先 (core/paint の TipStyle)。seed はかすれの筋の並び。
paint::TipStyle TipStyleOf(const Brush& b, uint32_t seed);
// 筆の太さ・間隔と筆圧の効き。
paint::StrokeShape StrokeShapeOf(const Brush& b);
// 混ぜる筆か (消しゴムでは混ぜない)。混ぜ方は mode に。
bool MixingBrush(const Brush& b, bool erase, paint::MixMode* mode = nullptr);
// 散布の用意した形の絵 (白・透明度が形。128 x 128。初めて使うときに作る)。null: なし・画像。
const paint::Raster* BuiltinScatterImage(ScatterShape shape);
// 散布のばらつき (核の ScatterStyle)。
paint::ScatterStyle ScatterStyleOf(const Brush& b, uint32_t seed);
// 止めていても濃くなる筆の、止めている間の 1 押しの間隔 (秒)。
inline constexpr float kBuildUpInterval = 1.f / 30.f;

class BrushStroke {
public:
    // `painter` で `target` に描き始める (how: 色・不透明度・消すか・範囲。濃度はここで筆から)。stringScale: 紐の長さ
    // (画面のピクセル) を絵のピクセルに直す倍率 (1 / 拡大率)。scatterImage: 散布の形が「画像」のときの絵 (筆の
    // scatter.image を読んだもの。null: 何も置かない)。
    void Begin(const Brush& b, paint::MaskedPaint& painter, paint::Raster* target, paint::MaskedPaint::Paint how, float stringScale, uint32_t seed,
               const paint::Raster* scatterImage = nullptr);
    // 入ってきた点 (筆圧はカーブを通した後・速さは画面のピクセル)。
    void Add(const paint::StrokePoint& p);
    // 押している間、フレームごとに経った時間 (秒)。止めていても濃くなる筆は、最後の 1 押しの所に kBuildUpInterval ごとに押す。
    void Hold(float seconds);
    // 離した: 残りを描く・後補正で描き直す・囲んだ所を塗る。
    void Finish();
    bool Active() const { return painter_ != nullptr; }
    bool Lasso() const { return lasso_; }
    // 囲んで塗る: なぞった点 (x0, y0, x1, y1, ...。描いている間に線を出す)。
    const std::vector<float>& LassoPoints() const { return lassoPoints_; }
    // 紐で引く: 描いている間の紐 (null: 使っていない)。
    const paint::StringFilter* String() const { return string_; }

private:
    void StampFiltered();
    void StampSmoothed();
    void StampDab(const paint::Dab& d);

    paint::MaskedPaint* painter_ = nullptr;
    bool lasso_ = false;
    std::vector<float> lassoPoints_;
    std::unique_ptr<paint::StrokeFilter> filter_;
    paint::StringFilter* string_ = nullptr;
    paint::CurveSmoother smoother_;
    paint::StrokeSpacer spacer_;
    paint::StrokeShape shape_;
    std::unique_ptr<paint::BrushTip> tip_;
    paint::TipStyle style_;
    bool scatter_ = false;        // 散布 (1 押しごとに形を置く)
    paint::Raster stamp_;         // 散布の形 (筆の太さに合わせて縮めた絵)
    paint::ScatterStyle scatterStyle_;
    bool stampImageColor_ = false;
    paint::Rgba8 color_;
    bool mixing_ = false;
    paint::MixState mix_;
    bool buildUp_ = false;
    bool hasLastDab_ = false;
    paint::Dab lastDab_;
    float holdTime_ = 0;
    int afterSmooth_ = 0;
    std::vector<paint::StrokePoint> stroke_, filtered_, smoothed_;
    std::vector<paint::Dab> dabs_;
};

// 筆の一覧の線の見本: `out` (透明にしてから) に、左から右へ S の字の線を 1 本 (筆圧は弱 → 強 → 弱・速さも変える)。
// 太さは見本の高さに収まるように縮める。囲んで塗るは丸い形を塗る。
void RenderBrushPreview(const Brush& b, paint::Raster& out, paint::Rgba8 color, const paint::Raster* scatterImage = nullptr);

}  // namespace rm::illustration
