#pragma once
// ストローク (ペンで引く 1 本の線) の流れ。純粋 - tests/TestPaint.cpp でテストする。設計: docs/PAINT.md 7 章。
//
//   ペンの点 → StrokeFilter (線の補正) → StrokeSpacer (間隔ごとの 1 押し) → BrushTip (1 押しの形) → MaskedPaint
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

// 1 押し。
struct Dab {
    float x = 0, y = 0;
    float radius = 1;    // ピクセル
    float strength = 1;  // 0..1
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

// 筆の大きさと筆圧の効き。
struct StrokeShape {
    float size = 10.f;           // 直径 (ピクセル)
    float spacing = 0.1f;        // 1 押しの間隔 (直径に対する割合)
    bool pressureSize = true;    // 筆圧で太さが変わる
    bool pressureOpacity = false;  // 筆圧で濃さが変わる
    float minSize = 0.f;         // 筆圧 0 のときの太さ (size に対する割合 0..1)
};
float DabRadius(const StrokeShape& s, float pressure);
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

}  // namespace rm::paint
