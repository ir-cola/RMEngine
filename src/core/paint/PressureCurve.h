#pragma once
// 筆圧のカーブ: ペンの押し方 (0..1) → 筆の強さ (0..1)。純粋 - tests/TestPaint.cpp。設計: docs/PAINT.md 6 章。
//
// 点 (x = 押し方, y = 強さ) を通る、なめらかで、点の間で行き過ぎない曲線 (単調な 3 次エルミート補間。
// Fritsch-Carlson: 点が上がり続けていれば、曲線も下がらない)。両端の点は x = 0 と x = 1 にあり、上下だけ動く。

#include <span>
#include <vector>

namespace rm::paint {

struct CurvePoint {
    float x = 0, y = 0;
    bool operator==(const CurvePoint&) const = default;
};

inline constexpr size_t kMaxCurvePoints = 8;     // 両端を入れて
inline constexpr float kMinCurvePointGap = 0.02f;  // 点と点の x の間 (これより近い点は捨てる)

// まっすぐ (押した強さのまま): (0, 0)〜(1, 1)。
std::vector<CurvePoint> LinearCurve();

// 使える形にする: 0..1 に収め、x の順に並べ、近すぎる点を捨て、両端を x = 0 と x = 1 に置き、kMaxCurvePoints までにする。
// 点が 2 つより少なければ LinearCurve。
std::vector<CurvePoint> NormalizeCurve(std::vector<CurvePoint> points);

// x (押し方) のときの強さ。points は NormalizeCurve したもの。答えは 0..1。
float EvalCurve(std::span<const CurvePoint> points, float x);

}  // namespace rm::paint
