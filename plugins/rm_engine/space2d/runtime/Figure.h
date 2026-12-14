#pragma once
// 2D 空間 - 平面の図形の点の並び (docs/NEXT_DESIGN.md 3-c)。描く部品「図形 (2D)」(ゲーム制作 × 2D) と
// 物理のコライダー (2D) の両方がここから形を作る (式を 2 か所に書かない)。
//
//   長方形      幅 x 高さ (中心が原点)
//   円          幅 x 高さの楕円 (1 周を segments x 2 個に分ける)
//   直角三角形  幅 x 高さ。直角は左下 (向きは回転と負の大きさで変える)
//   半円        幅 x 高さの楕円の上半分 (平らな辺が下)。囲む箱 (幅 x 高さの半分) の中心が原点。segments 個に分ける
//   台形        下の辺が幅・高さ。上の辺は幅 x topRatio、真ん中から幅 x topShift だけ右へ
//   凸の多角形  `points` の凸包 (へこんだ点は使わない)
//
// どれも反時計回りの凸の多角形。`scale` (符号付き: 負は鏡に映す) を点に掛けてから凸包を作るので、鏡に映しても
// 反時計回りのまま。純粋 - tests/TestFigure2D.cpp でテストする。

#include "base/Math.h"

#include <span>
#include <vector>

namespace rm::space2d {

enum class FigureKind { Rect, Circle, RightTriangle, SemiCircle, Trapezoid, Polygon };

struct FigureParams {
    Vec2 size{1, 1};             // 凸の多角形には使わない
    int segments = 24;           // 半円を分ける数 (円はその 2 倍)。8 .. 64
    float topRatio = 0.5f;       // 台形: 上の辺 / 下の辺 (0 .. 1)
    float topShift = 0.f;        // 台形: 上の辺のずれ (幅に対する割合。-0.5 .. 0.5)
    std::span<const Vec2> points;  // 凸の多角形
};

// 図形の点の並び (反時計回り・凸)。面積の無い形 (点が 3 つ未満・一直線) は空。`concaveDropped`: 凸の多角形の点の
// うち、凸包に入らなかった (へこんでいた・重なっていた) 点があったら true。
std::vector<Vec2> FigureOutline(FigureKind kind, const FigureParams& params, Vec2 scale = {1, 1}, bool* concaveDropped = nullptr);

// 点を包む凸の多角形 (反時計回り。一直線の点・重なった点は除く)。面積が無ければ空。
std::vector<Vec2> ConvexHull(std::vector<Vec2> points);

// 符号付きの面積 (反時計回りが +)。
float SignedArea(std::span<const Vec2> polygon);

}  // namespace rm::space2d
