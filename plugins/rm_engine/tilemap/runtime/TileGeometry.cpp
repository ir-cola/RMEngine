#include "rm_engine/tilemap/runtime/TileGeometry.h"

#include "core/paint/GridPaint.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace rm::tilemap {

namespace {

constexpr float kSqrt3 = 1.7320508f;

int Odd(int v) { return v & 1; }  // (負でも 0 / 1: 2 の補数)
int Floor(float v) { return static_cast<int>(std::floor(std::clamp(v, -1e9f, 1e9f))); }

Cell IsoCellOfPoint(Vec2 cell, Vec2 p) {
    const float u = p.x / (cell.x * 0.5f), v = (p.y - cell.y * 0.5f) / (cell.y * 0.5f);  // u = x - y, v = x + y
    return {Floor((u + v) * 0.5f + 0.5f), Floor((v - u) * 0.5f + 0.5f)};
}

// 六角: 正六角形になるように伸ばしてから、真ん中が一番近いマス。
Cell HexCellOfPoint(const GridGeometry& g, Vec2 p) {
    const bool pointy = g.shape == GridShape::HexPointy;
    const float w = g.cell.x, h = g.cell.y;
    const float kx = pointy ? 1.f : (2.f * h / kSqrt3) / w, ky = pointy ? (2.f * w / kSqrt3) / h : 1.f;
    const Cell guess = pointy ? Cell{Floor(p.x / w), Floor(p.y / (0.75f * h))} : Cell{Floor(p.x / (0.75f * w)), Floor(p.y / h)};
    Cell best = guess;
    float bestD = 1e30f;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const Cell c{guess.x + dx, guess.y + dy};
            const Vec2 q = CenterOf(g, c);
            const float ex = (p.x - q.x) * kx, ey = (p.y - q.y) * ky;
            if (const float d = ex * ex + ey * ey; d < bestD) bestD = d, best = c;
        }
    }
    return best;
}

// 六角の番号 → 軸座標 (q, r)。線を引くのに使う。
Cell ToAxial(GridShape s, Cell c) {
    if (s == GridShape::HexPointy) return {c.x - (c.y - Odd(c.y)) / 2, c.y};
    return {c.x, c.y - (c.x - Odd(c.x)) / 2};
}
Cell FromAxial(GridShape s, Cell a) {
    if (s == GridShape::HexPointy) return {a.x + (a.y - Odd(a.y)) / 2, a.y};
    return {a.x, a.y + (a.x - Odd(a.x)) / 2};
}

}  // namespace

Vec2 UsualCell(GridShape s) {
    switch (s) {
        case GridShape::Isometric:
        case GridShape::Staggered: return {1, 0.5f};
        case GridShape::HexPointy: return {1, 2.f / kSqrt3};
        case GridShape::HexFlat: return {2.f / kSqrt3, 1};
        default: return {1, 1};
    }
}

Cell StaggeredToIso(Cell c) { return {(c.y + 2 * c.x + Odd(c.y)) / 2, (c.y - 2 * c.x - Odd(c.y)) / 2}; }

Cell IsoToStaggered(Cell c) {
    const int y = c.x + c.y;
    return {(c.x - c.y - Odd(y)) / 2, y};
}

Vec2 IsoLatticeToPlane(const GridGeometry& g, Vec2 uv) {
    const float shift = g.shape == GridShape::Staggered ? g.cell.x * 0.5f : 0.f;
    return {(uv.x - uv.y) * g.cell.x * 0.5f + shift, (uv.x + uv.y) * g.cell.y * 0.5f};
}

Vec2 CenterOf(const GridGeometry& g, Cell c) {
    const float w = g.cell.x, h = g.cell.y, x = static_cast<float>(c.x), y = static_cast<float>(c.y);
    switch (g.shape) {
        case GridShape::Isometric: return {(x - y) * w * 0.5f, (x + y + 1) * h * 0.5f};
        case GridShape::Staggered: return {(x + 0.5f * static_cast<float>(Odd(c.y))) * w + w * 0.5f, y * h * 0.5f + h * 0.5f};
        case GridShape::HexPointy: return {(x + 0.5f * static_cast<float>(Odd(c.y))) * w + w * 0.5f, y * h * 0.75f + h * 0.5f};
        case GridShape::HexFlat: return {x * w * 0.75f + w * 0.5f, (y + 0.5f * static_cast<float>(Odd(c.x))) * h + h * 0.5f};
        default: return {(x + 0.5f) * w, (y + 0.5f) * h};
    }
}

Cell CellOfPoint(const GridGeometry& g, Vec2 p) {
    switch (g.shape) {
        case GridShape::Isometric: return IsoCellOfPoint(g.cell, p);
        case GridShape::Staggered: return IsoToStaggered(IsoCellOfPoint(g.cell, {p.x - g.cell.x * 0.5f, p.y}));
        case GridShape::HexPointy:
        case GridShape::HexFlat: return HexCellOfPoint(g, p);
        default: return CellAt(p, g.cell);
    }
}

std::vector<Vec2> OutlineOf(const GridGeometry& g, Cell c) {
    const Vec2 m = CenterOf(g, c);
    const float a = g.cell.x * 0.5f, b = g.cell.y * 0.5f;
    switch (g.shape) {
        case GridShape::Isometric:
        case GridShape::Staggered: return {{m.x, m.y - b}, {m.x + a, m.y}, {m.x, m.y + b}, {m.x - a, m.y}};
        case GridShape::HexPointy: return {{m.x, m.y - b}, {m.x + a, m.y - b * 0.5f}, {m.x + a, m.y + b * 0.5f}, {m.x, m.y + b}, {m.x - a, m.y + b * 0.5f}, {m.x - a, m.y - b * 0.5f}};
        case GridShape::HexFlat: return {{m.x + a * 0.5f, m.y - b}, {m.x + a, m.y}, {m.x + a * 0.5f, m.y + b}, {m.x - a * 0.5f, m.y + b}, {m.x - a, m.y}, {m.x - a * 0.5f, m.y - b}};
        default: return {{m.x - a, m.y - b}, {m.x + a, m.y - b}, {m.x + a, m.y + b}, {m.x - a, m.y + b}};
    }
}

std::optional<Cell> NeighborOf(GridShape shape, Cell c, int dir) {
    static constexpr Cell kSquare[8] = {{0, 1}, {1, 1}, {1, 0}, {1, -1}, {0, -1}, {-1, -1}, {-1, 0}, {-1, 1}};
    const int d = ((dir % 8) + 8) % 8;
    switch (shape) {
        case GridShape::Staggered: {
            const Cell i = StaggeredToIso(c);
            return IsoToStaggered({i.x + kSquare[d].x, i.y + kSquare[d].y});
        }
        case GridShape::HexPointy: {
            const int o = Odd(c.y);
            switch (d) {
                case 1: return Cell{c.x + o, c.y + 1};
                case 2: return Cell{c.x + 1, c.y};
                case 3: return Cell{c.x + o, c.y - 1};
                case 5: return Cell{c.x + o - 1, c.y - 1};
                case 6: return Cell{c.x - 1, c.y};
                case 7: return Cell{c.x + o - 1, c.y + 1};
                default: return std::nullopt;  // (上下は辺を接しない)
            }
        }
        case GridShape::HexFlat: {
            const int o = Odd(c.x);
            switch (d) {
                case 0: return Cell{c.x, c.y + 1};
                case 1: return Cell{c.x + 1, c.y + o};
                case 3: return Cell{c.x + 1, c.y + o - 1};
                case 4: return Cell{c.x, c.y - 1};
                case 5: return Cell{c.x - 1, c.y + o - 1};
                case 7: return Cell{c.x - 1, c.y + o};
                default: return std::nullopt;  // (左右は辺を接しない)
            }
        }
        default: return Cell{c.x + kSquare[d].x, c.y + kSquare[d].y};
    }
}

std::vector<Cell> EdgeNeighbors(GridShape shape, Cell c) {
    std::vector<Cell> out;
    for (int d = 0; d < 8; d += IsHex(shape) ? 1 : 2) {
        if (const auto n = NeighborOf(shape, c, d)) out.push_back(*n);
    }
    return out;
}

std::vector<Cell> LineOf(GridShape shape, Cell a, Cell b) {
    if (shape == GridShape::Staggered) {
        std::vector<Cell> out = paint::LineCells(StaggeredToIso(a), StaggeredToIso(b));
        for (Cell& c : out) c = IsoToStaggered(c);
        return out;
    }
    if (!IsHex(shape)) return paint::LineCells(a, b);
    // 立方体座標で真ん中を結び、丸める。
    const Cell s = ToAxial(shape, a), e = ToAxial(shape, b);
    const int dq = e.x - s.x, dr = e.y - s.y;
    const long long n = std::max<long long>({std::llabs(dq), std::llabs(dr), std::llabs(static_cast<long long>(dq) + dr)});
    if (n <= 0) return {a};
    if (n > static_cast<long long>(paint::kMaxPaintCells)) return {};
    std::vector<Cell> out;
    for (long long i = 0; i <= n; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(n);
        const double q = s.x + dq * t + 1e-6, r = s.y + dr * t + 1e-6, z = -q - r;
        double rq = std::round(q), rr = std::round(r), rz = std::round(z);
        const double eq = std::fabs(rq - q), er = std::fabs(rr - r), ez = std::fabs(rz - z);
        if (eq > er && eq > ez) rq = -rr - rz;
        else if (er > ez) rr = -rq - rz;
        out.push_back(FromAxial(shape, {static_cast<int>(rq), static_cast<int>(rr)}));
    }
    return out;
}

int DepthRow(GridShape shape, Cell c) {
    if (shape == GridShape::Isometric) return c.x + c.y;
    if (shape == GridShape::HexFlat) return 2 * c.y + Odd(c.x);
    return c.y;
}

}  // namespace rm::tilemap
