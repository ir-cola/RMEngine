#include "rm_engine/navigation/runtime/GridPath.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <queue>

namespace rm::navigation {

namespace {

struct Step {
    int dx, dy;
};
// 4 → 8 → 16 の順 (前の向きの数は後ろの一部)。
constexpr Step kSteps[] = {{1, 0},  {-1, 0}, {0, 1},  {0, -1}, {1, 1},  {-1, 1},  {1, -1},  {-1, -1},
                           {2, 1},  {1, 2},  {-1, 2}, {-2, 1}, {-2, -1}, {-1, -2}, {1, -2}, {2, -1}};

float Passable(const GridQuery& q, GridCell c) {
    if (c.x < q.min.x || c.y < q.min.y || c.x > q.max.x || c.y > q.max.y || !q.cost) return 0;
    const float v = q.cost(c);
    return v > 0 && std::isfinite(v) ? std::max(v, 1.f) : 0.f;
}

// 残りの長さの当て推量 (向きの数に合わせて、実際より長くならない)。
float Heuristic(GridCell a, GridCell b, GridDirections d) {
    const float dx = static_cast<float>(std::abs(a.x - b.x)), dy = static_cast<float>(std::abs(a.y - b.y));
    if (d == GridDirections::Four) return dx + dy;
    if (d == GridDirections::Eight) return std::max(dx, dy) + (std::sqrt(2.f) - 1.f) * std::min(dx, dy);
    return std::sqrt(dx * dx + dy * dy);  // 16: まっすぐの長さより短くは行けない
}

}  // namespace

std::vector<GridCell> GridLineCells(GridCell a, GridCell b) {
    // 真ん中から真ん中への線が通るマス (格子の線をまたぐ順)。整数だけで比べる。
    std::vector<GridCell> out{a};
    const int nx = std::abs(b.x - a.x), ny = std::abs(b.y - a.y);
    const int sx = b.x > a.x ? 1 : -1, sy = b.y > a.y ? 1 : -1;
    GridCell p = a;
    for (int ix = 0, iy = 0; ix < nx || iy < ny;) {
        // 次の縦の線 (ix + 0.5) / nx と横の線 (iy + 0.5) / ny のどちらが先か。
        const long long lhs = (1LL + 2LL * ix) * ny, rhs = (1LL + 2LL * iy) * nx;
        if (lhs == rhs) {  // ちょうど角: 両側のマスも通る
            out.push_back({p.x + sx, p.y});
            out.push_back({p.x, p.y + sy});
            p.x += sx, p.y += sy;
            ++ix, ++iy;
        } else if (lhs < rhs) {
            p.x += sx;
            ++ix;
        } else {
            p.y += sy;
            ++iy;
        }
        out.push_back(p);
    }
    return out;
}

std::vector<GridCell> GridStepCells(GridCell from, GridCell to) {
    std::vector<GridCell> cells = GridLineCells(from, to);
    cells.erase(cells.begin());
    return cells;
}

bool GridLineClear(GridCell a, GridCell b, const GridQuery& q) {
    for (const GridCell c : GridLineCells(a, b)) {
        if (Passable(q, c) <= 0) return false;
    }
    return true;
}

std::vector<GridCell> FindGridPath(GridCell from, GridCell to, const GridQuery& q) {
    if (Passable(q, from) <= 0 || Passable(q, to) <= 0) return {};
    if (from == to) return {from};
    const long long w = static_cast<long long>(q.max.x) - q.min.x + 1, h = static_cast<long long>(q.max.y) - q.min.y + 1;
    if (w <= 0 || h <= 0 || w * h > 16'000'000) return {};
    const auto index = [&](GridCell c) { return static_cast<size_t>((c.y - q.min.y) * w + (c.x - q.min.x)); };
    std::vector<float> best(static_cast<size_t>(w * h), INFINITY);
    std::vector<int> parent(static_cast<size_t>(w * h), -1);
    std::vector<char> closed(static_cast<size_t>(w * h), 0);
    struct Open {
        float f, h;
        uint32_t order;
        GridCell cell;
        bool operator<(const Open& o) const {  // priority_queue は大きい方が先: 逆に
            if (f != o.f) return f > o.f;
            if (h != o.h) return h > o.h;
            return order > o.order;
        }
    };
    std::priority_queue<Open> open;
    uint32_t order = 0;
    best[index(from)] = 0;
    open.push({Heuristic(from, to, q.directions), Heuristic(from, to, q.directions), order++, from});
    const int steps = static_cast<int>(q.directions);
    int expanded = 0;
    while (!open.empty()) {
        const Open o = open.top();
        open.pop();
        const size_t at = index(o.cell);
        if (closed[at]) continue;
        closed[at] = 1;
        if (o.cell == to) {
            std::vector<GridCell> path;
            for (int i = static_cast<int>(at); i >= 0; i = parent[static_cast<size_t>(i)]) {
                path.push_back({static_cast<int>(i % w) + q.min.x, static_cast<int>(i / w) + q.min.y});
            }
            std::reverse(path.begin(), path.end());
            return path;
        }
        if (++expanded > q.maxNodes) return {};
        for (int s = 0; s < steps; ++s) {
            const Step st = kSteps[s];
            const GridCell next{o.cell.x + st.dx, o.cell.y + st.dy};
            if (Passable(q, next) <= 0) continue;
            const size_t n = index(next);
            if (closed[n]) continue;
            // 線が通るマスが全部通れること (角を切らない)。費用は入るマスの平均。
            float sum = 0;
            int count = 0;
            bool blocked = false;
            if (st.dx == 0 || st.dy == 0) {
                sum = Passable(q, next);
                count = 1;
            } else {
                for (const GridCell c : GridStepCells(o.cell, next)) {
                    const float v = Passable(q, c);
                    if (v <= 0) {
                        blocked = true;
                        break;
                    }
                    sum += v;
                    ++count;
                }
            }
            if (blocked || count == 0) continue;
            // (斜めの角の両側は通れることだけ見て、費用は入るマスの物: 8 方向で普通のオクタイルになる)
            const float cost = std::abs(st.dx) == 1 && std::abs(st.dy) == 1 ? Passable(q, next) : sum / static_cast<float>(count);
            const float g = best[at] + std::sqrt(static_cast<float>(st.dx * st.dx + st.dy * st.dy)) * cost;
            if (g >= best[n] - 1e-5f) continue;
            best[n] = g;
            parent[n] = static_cast<int>(at);
            const float rest = Heuristic(next, to, q.directions);
            open.push({g + rest, rest, order++, next});
        }
    }
    return {};
}

std::vector<GridCell> SmoothGridPath(const std::vector<GridCell>& path, const GridQuery& q) {
    if (path.size() <= 2) return path;
    const auto cheap = [&](GridCell a, GridCell b) {
        for (const GridCell c : GridLineCells(a, b)) {
            const float v = Passable(q, c);
            if (v <= 0 || v > 1.f) return false;
        }
        return true;
    };
    std::vector<GridCell> out{path.front()};
    size_t from = 0;
    while (from + 1 < path.size()) {
        size_t to = from + 1;
        while (to + 1 < path.size() && cheap(path[from], path[to + 1])) ++to;
        out.push_back(path[to]);
        from = to;
    }
    return out;
}

bool GridReservations::Reserve(const std::vector<GridCell>& cells, int owner) {
    for (const GridCell c : cells) {
        const int o = Owner(c);
        if (o != 0 && o != owner) return false;
    }
    for (const GridCell c : cells) cells_[Key(c)] = owner;
    return true;
}

void GridReservations::Release(GridCell cell, int owner) {
    const auto it = cells_.find(Key(cell));
    if (it != cells_.end() && it->second == owner) cells_.erase(it);
}

void GridReservations::ReleaseAll(int owner) {
    std::erase_if(cells_, [owner](const auto& kv) { return kv.second == owner; });
}

int GridReservations::Owner(GridCell cell) const {
    const auto it = cells_.find(Key(cell));
    return it != cells_.end() ? it->second : 0;
}

}  // namespace rm::navigation
