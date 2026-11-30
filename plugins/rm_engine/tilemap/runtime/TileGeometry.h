#pragma once
// タイルマップ - マスの形 (設計図 3-6・段階 7) と「マス ↔ 平面」の計算。形の違いはここ 1 か所 (憲法 2)。
// 純粋 - tests/TestTilemap.cpp。
//
// `cell` はマスの外接する四角の大きさ (単位)。Y は上。
//   四角                  マス (x, y) は [x, x+1) x [y, y+1)
//   ひし形 (アイソメ)      +x は右上、+y は左上へ。真ん中は ((x-y)w/2, (x+y+1)h/2)
//   ずらしたひし形        奇数の行を右へ半分。行は h/2 ずつ上がる (画面では長方形に並ぶ)
//   六角 (とがりが上)     奇数の行を右へ半分。行は 3h/4 ずつ
//   六角 (平らが上)       奇数の列を上へ半分。列は 3w/4 ずつ
// まわりの向き (AutoDir: 上から時計回りの 8 つ) は、四角とひし形はマスの番号の向き。六角は 6 つ (使わない向きは無し)。

#include "base/Math.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/tilemap/runtime/TileCell.h"

#include <optional>
#include <vector>

namespace rm::tilemap {

RM_ENUM(Label="マスの形")
enum class GridShape {
    RM_ITEM(Label="四角") Square,
    RM_ITEM(Label="ひし形 (アイソメ)") Isometric,
    RM_ITEM(Label="ずらしたひし形") Staggered,
    RM_ITEM(Label="六角 (とがりが上)") HexPointy,
    RM_ITEM(Label="六角 (平らが上)") HexFlat,
};

struct GridGeometry {
    GridShape shape = GridShape::Square;
    Vec2 cell{1, 1};
    bool operator==(const GridGeometry& o) const { return shape == o.shape && cell == o.cell; }
};

inline bool IsHex(GridShape s) { return s == GridShape::HexPointy || s == GridShape::HexFlat; }
// その形のふつうのマスの大きさ (幅 1。ひし形は高さ 0.5、六角は正六角形)。
Vec2 UsualCell(GridShape s);
// マス → 真ん中。
Vec2 CenterOf(const GridGeometry& g, Cell c);
// 点のあるマス。
Cell CellOfPoint(const GridGeometry& g, Vec2 p);
// マスの外形 (反時計回り)。
std::vector<Vec2> OutlineOf(const GridGeometry& g, Cell c);
// 向き `dir` (0〜7: 上から時計回り) の隣。六角の使わない向きは無し。
std::optional<Cell> NeighborOf(GridShape shape, Cell c, int dir);
// 辺を接する隣 (四角・ひし形は 4、六角は 6)。塗りつぶし。
std::vector<Cell> EdgeNeighbors(GridShape shape, Cell c);
// `a` から `b` まで、すき間なく通るマス (筆の線)。
std::vector<Cell> LineOf(GridShape shape, Cell a, Cell b);
// 画面の奥行きの段 (大きいほど上 = 奥)。同じ段のマスは同じ高さ。
int DepthRow(GridShape shape, Cell c);

// ひし形の番号 ↔ ずらしたひし形の番号 (同じ並びを違う数え方で)。
Cell StaggeredToIso(Cell c);
Cell IsoToStaggered(Cell c);
// ひし形の番号の空間 (u, v) → 平面。u, v は真ん中で 番号 + 0.5 (四角のマス目と同じ数え方)。
Vec2 IsoLatticeToPlane(const GridGeometry& g, Vec2 lattice);

}  // namespace rm::tilemap
