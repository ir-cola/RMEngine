#pragma once
// ストローク (ペンで引く 1 本の線) の流れ。純粋 - tests/TestPaint.cpp でテストする。設計: docs/PAINT.md 7 章。
//
//   ペンの点 → StrokeFilter (線の補正) → CurveSmoother (点の間を曲線で埋める) → StrokeSpacer (間隔ごとの 1 押し)
//            → BrushTip (1 押しの形) → MaskedPaint
//
// 線の補正 (手ぶれ補正) と筆の種類は後で足す: StrokeFilter / BrushTip を受け継いだ型を足せば、絵のソフトの
// ほかの所は変えなくてよい。今あるのは「そのまま」(StrokeFilter そのもの) と「丸」(RoundTip) だけ。

#include "core/paint/Raster.h"

#include <vector>

namespace rm::paint {

// 入ってきた 1 点。位置は絵のピクセル (小数あり)、筆圧 0..1 (マウスは 1)。
struct StrokePoint {
    float x = 0, y = 0;
    float pressure = 1.f;
    float taper = 1.f;  // 太さに掛ける (入り抜き: StrokeFilters.h の TaperFilter)。筆圧とは別 (マウスでも効く)
    float speed = 0.f;  // ペンの速さ (画面のピクセル / 入ってきた点 1 つ。かすれ: FormTip)
};

// 線の補正。既定 (この型そのもの) は、点をそのまま通す。
class StrokeFilter {
public:
    virtual ~StrokeFilter() = default;
    virtual void Begin() {}
    // 点 `p` が来た: 描く点を `out` に足す (遅らせてもよい: 補正は後の点を見てから出すことがある)。
    virtual void Add(const StrokePoint& p, std::vector<StrokePoint>& out) { out.push_back(p); }
    // ペンを離した: 残りの点を `out` に足す。
    virtual void Finish(std::vector<StrokePoint>& out) { (void)out; }
};

// 点と点を曲線でつなぎ、間を細かい点で埋める (向心 Catmull-Rom: 点が近くても輪や尖りができない)。
// ペンやマウスの点は 1 秒に 100 回ほど: 速く描くと点がまばらで、直線でつなぐと角ばる。曲線は入ってきた点を
// 必ず通る。曲がり方は次の点で決まるので 1 点遅れて出し、Finish で最後の区間を出す。筆圧は点の間で直線。
class CurveSmoother {
public:
    static constexpr float kStep = 1.f;      // 埋める点の間隔 (ピクセル。これより細かくは出さない)
    static constexpr float kMinMove = 0.2f;  // これより近い点は位置を足さない (筆圧だけ新しくする)

    void Begin();
    void Add(const StrokePoint& p, std::vector<StrokePoint>& out);
    void Finish(std::vector<StrokePoint>& out);

private:
    // p1 から p2 までの曲線 (p1 は出さず、p2 は出す)。p0・p3 は前後の点 (曲がり方)。
    static void Segment(StrokePoint p0, const StrokePoint& p1, const StrokePoint& p2, StrokePoint p3, std::vector<StrokePoint>& out);

    StrokePoint pts_[3];  // まだ曲線にしていない、最後の点たち (古い順)
    int count_ = 0;
};

// 1 押し。
struct Dab {
    float x = 0, y = 0;
    float radius = 1;    // ピクセル
    float strength = 1;  // 0..1
    float dirX = 1, dirY = 0;  // 線の向き (長さ 1。最初の 1 押しは右向き)
    float speed = 0;           // StrokePoint::speed
    int index = 0;             // 線の中の何番目の 1 押しか (散らす粒の並び: FormTip)
};

// 1 押しの形。
class BrushTip {
public:
    virtual ~BrushTip() = default;
    virtual void Stamp(MaskedPaint& paint, const Dab& dab) const = 0;
};

// 丸 (硬さつき)。
class RoundTip final : public BrushTip {
public:
    explicit RoundTip(float hardness = 1.f) : hardness_(hardness) {}
    void Stamp(MaskedPaint& paint, const Dab& dab) const override { paint.Dab(dab.x, dab.y, dab.radius, hardness_, dab.strength); }

private:
    float hardness_;
};

// 形のある筆先 (2026-12-17。docs/PAINT.md 7 章): 平たい (角度つき) とかすれ。1 押しは MaskedPaint::ShapedDab。
struct TipStyle {
    float hardness = 1.f;   // 0..1
    float roundness = 1.f;  // 短い方 / 長い方 (1: 丸)
    float angle = 0.f;      // 長い方の向き (ラジアン。絵に対して決まった向き: マーカーの先)
    float dry = 0.f;        // かすれ 0..1 (速く引いたときに抜ける筋の割合)
    uint32_t seed = 0;      // かすれの筋の並び (1 本の線の中で同じ)・散らす粒の並び
    // 紙の目 (PaperGrain.h)。grainAmount 0: 使わない。
    GrainKind grain = GrainKind::None;
    float grainAmount = 0.f;
    float grainScale = 1.f;
    // 散らす (スプレー): 1 押しを、筆の丸の中に散らばる小さな粒 sprayCount 個にする (0: 散らさない)。
    // 粒の半径は 1 押しの半径 x spraySize (0.5 ピクセルより小さくはしない)。
    int sprayCount = 0;
    float spraySize = 0.1f;
    // 丸・かすれなし・紙の目なし・散らさない (RoundTip で描ける)。
    bool Plain() const { return roundness >= 1.f && dry <= 0.f && (grain == GrainKind::None || grainAmount <= 0.f) && sprayCount <= 0; }
};
// かすれの効き (0..1): ペンの速さ (StrokePoint::speed) が kDrySlow で 0、kDryFast で 1 (間はなめらかに)。
inline constexpr float kDrySlow = 3.f, kDryFast = 16.f;
float DryAmount(float dry, float speed);
// 1 押し (散らさないとき) の形 (MaskedPaint::ShapedDab・MixDab に渡す)。
DabForm DabFormOf(const TipStyle& style, const Dab& dab);
// 散らす粒の i 番目 (0..sprayCount-1) の形。粒の位置は筆の丸の中に一様 (seed・dab.index・i で決まる)。
DabForm SprayDot(const TipStyle& style, const Dab& dab, int i);
class FormTip final : public BrushTip {
public:
    explicit FormTip(const TipStyle& style) : style_(style) {}
    void Stamp(MaskedPaint& paint, const Dab& dab) const override;

private:
    TipStyle style_;
};

// 散布 (P3b。docs/PAINT.md 7 章): 1 押しごとに形 (絵) を置き、位置・大きさ・向き・色をばらつかせる。
enum class StampShape : uint8_t { Leaf, Star, Petal, Grass, Circle, Heart };
// 用意した形の絵 (白。透明度が形。縁はなめらか)。side x side、形の「上」は絵の上。
Raster MakeStampShape(StampShape shape, int side);
struct ScatterStyle {
    int count = 1;            // 1 押しで置く数
    float spread = 1.f;       // 位置のばらつき (1 押しの半径に対する割合。0: 線の上)
    float sizeJitter = 0.f;   // 大きさのばらつき 0..1 (小さくなる向きだけ)
    float angleJitter = 0.f;  // 向きのばらつき (ラジアン。±)
    bool followLine = false;  // 形の上を線の進む向きに
    float hueJitter = 0.f;    // 色相のばらつき 0..1 (1: ±半周)
    float lightJitter = 0.f;  // 明るさのばらつき 0..1 (1: ±50%)
    uint32_t seed = 0;
};
// i 番目 (0..count-1) の形 (seed・dab.index・i で決まる)。color: 描く色。
StampForm ScatterStamp(const ScatterStyle& s, const Dab& dab, Rgba8 color, int i);

// 筆の大きさと筆圧の効き。
struct StrokeShape {
    float size = 10.f;           // 直径 (ピクセル)
    float spacing = 0.1f;        // 1 押しの間隔 (直径に対する割合)
    bool pressureSize = true;    // 筆圧で太さが変わる
    bool pressureOpacity = false;  // 筆圧で濃さが変わる
    float minSize = 0.f;         // 筆圧 0 のときの太さ (size に対する割合 0..1)
};
float DabRadius(const StrokeShape& s, float pressure, float taper = 1.f);
// 筆の「濃度」(0..1) を 1 押しの濃さ (MaskedPaint::Paint::flow) に直す。1 押しは直径 x spacing ごとなので、
// 1 か所に約 1 / spacing 回重なる。1 回なぞったとき真ん中が「濃度」の割合になるように、
// 1 - (1 - 濃度)^spacing にする (間隔を変えても、1 回なぞった濃さは変わらない)。濃度 1 は 1。
float DabFlow(float density, float spacing);
float DabStrength(const StrokeShape& s, float pressure);

// 点の並びを、間隔ごとの 1 押しに分ける。筆圧は点の間を直線でつなぐ。最初の点で 1 押し。
class StrokeSpacer {
public:
    void Begin(const StrokeShape& shape);
    void Add(const StrokePoint& p, std::vector<Dab>& out);

private:
    StrokeShape shape_;
    StrokePoint last_;
    bool started_ = false;
    int count_ = 0;       // 出した 1 押しの数 (Dab::index)
    float traveled_ = 0;  // 最後の 1 押しから進んだ距離
};

// 決まった太さの折れ線の 1 押し (直線・図形の縁: 筆圧は 1)。closed: 最後の点から最初の点へもつなぐ。
std::vector<Dab> PolylineDabs(const StrokeShape& shape, const std::vector<StrokePoint>& points, bool closed);
// 四角・楕円の縁の点 (時計回り)。楕円は細かさを大きさから決める。
std::vector<StrokePoint> RectOutline(float x0, float y0, float x1, float y1);
std::vector<StrokePoint> EllipseOutline(float cx, float cy, float rx, float ry);

// Shift を押している間の形: 線を 45 度ごとの向きに / 四角を正方形に (始点 (x0, y0) から見て、終点を直す)。
void SnapTo45(float x0, float y0, float& x1, float& y1);
void MakeSquare(float x0, float y0, float& x1, float& y1);
// 正の形の縦横比を保つ: (x0, y0) から (x1, y1) へのドラッグの箱を、横 / 縦 = aspect の箱にする (大きい方に合わせる。
// 向きはドラッグのまま)。aspect 1 は MakeSquare と同じ。
void FitAspect(float x0, float y0, float& x1, float& y1, float aspect);
// 正三角形 (頂点が上) の箱の 横 / 縦 = 2 / √3。正五角形 (頂点が上) の箱の 横 / 縦 = 2 sin72° / (1 + cos36°)。
inline constexpr float kRegularTriangleAspect = 1.1547005f;
inline constexpr float kPentagonAspect = 1.0514622f;
// 箱の中の三角形: 頂点が上の辺の真ん中、底辺が下の辺 (二等辺。箱が正三角形の比なら正三角形)。並びは時計回り。
std::vector<StrokePoint> TriangleOutline(float x0, float y0, float x1, float y1);
// 箱にぴったり入る五角形: 頂点が上。箱が kPentagonAspect の比なら正五角形 (違う比なら、その比に引き伸ばす)。
std::vector<StrokePoint> PentagonOutline(float x0, float y0, float x1, float y1);

}  // namespace rm::paint
