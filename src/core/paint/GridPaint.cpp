#include "core/paint/GridPaint.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <unordered_set>

namespace rm::paint {

std::vector<Cell> LineCells(Cell a, Cell b) {
    std::vector<Cell> out;
    const long long dx = std::llabs(static_cast<long long>(b.x) - a.x), dy = -std::llabs(static_cast<long long>(b.y) - a.y);
    if (dx > static_cast<long long>(kMaxPaintCells) || -dy > static_cast<long long>(kMaxPaintCells)) return {a, b};
    const int sx = a.x < b.x ? 1 : -1, sy = a.y < b.y ? 1 : -1;
    long long err = dx + dy;
    Cell p = a;
    out.reserve(static_cast<size_t>(std::max(dx, -dy)) + 1);
    for (;;) {
        out.push_back(p);
        if (p == b) break;
        const long long e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            p.x += sx;
        }
        if (e2 <= dx) {
            err += dx;
            p.y += sy;
        }
    }
    return out;
}

long long RectCount(Cell a, Cell b) {
    const long long w = std::llabs(static_cast<long long>(b.x) - a.x) + 1, h = std::llabs(static_cast<long long>(b.y) - a.y) + 1;
    return w * h;
}

std::vector<Cell> RectCells(Cell a, Cell b, bool outline) {
    if (RectCount(a, b) > static_cast<long long>(kMaxPaintCells)) return {};
    const int x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
    std::vector<Cell> out;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            if (outline && y != y0 && y != y1 && x != x0 && x != x1) continue;
            out.push_back({x, y});
        }
    }
    return out;
}

std::vector<Cell> FloodCells(Cell start, Cell mn, Cell mx, const std::function<bool(Cell)>& same, bool* over) {
    return FloodCells(start, mn, mx, same,
                      [](Cell c) { return std::vector<Cell>{{c.x + 1, c.y}, {c.x - 1, c.y}, {c.x, c.y + 1}, {c.x, c.y - 1}}; }, over);
}

std::vector<Cell> FloodCells(Cell start, Cell mn, Cell mx, const std::function<bool(Cell)>& same, const std::function<std::vector<Cell>(Cell)>& neighbors,
                             bool* over) {
    if (over) *over = false;
    auto inside = [&](Cell c) { return c.x >= mn.x && c.x <= mx.x && c.y >= mn.y && c.y <= mx.y; };
    if (!same || !inside(start) || !same(start)) return {};
    auto key = [](Cell c) { return (static_cast<uint64_t>(static_cast<uint32_t>(c.x)) << 32) | static_cast<uint32_t>(c.y); };
    std::unordered_set<uint64_t> seen{key(start)};
    std::vector<Cell> out{start};
    // out を順に調べながら伸ばす (幅優先。呼び出しを入れ子にしないので、大きな所でも溢れない)。
    for (size_t i = 0; i < out.size(); ++i) {
        const Cell c = out[i];
        for (const Cell n : neighbors(c)) {
            if (!inside(n) || !seen.insert(key(n)).second || !same(n)) continue;
            out.push_back(n);
            if (out.size() > kMaxPaintCells) {
                if (over) *over = true;
                return {};
            }
        }
    }
    return out;
}

}  // namespace rm::paint
