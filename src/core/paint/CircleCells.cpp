#include "core/paint/CircleCells.h"

#include <algorithm>
#include <cmath>

namespace rm::paint {

int FloorCell(double v) {
    const double f = std::floor(v);
    return f < -kCellEdge ? -kCellEdge : f > kCellEdge ? kCellEdge : static_cast<int>(f);
}

CircleBox CircleBounds(float x, float y, float radius, float cellSize) {
    const float r = std::isfinite(radius) ? std::max(radius, 0.f) : 0.f;
    CircleBox b;
    b.middle = {FloorCell(x / cellSize), FloorCell(y / cellSize)};
    b.mn = {std::min(FloorCell((x - r) / cellSize), b.middle.x), std::min(FloorCell((y - r) / cellSize), b.middle.y)};
    b.mx = {std::max(FloorCell((x + r) / cellSize), b.middle.x), std::max(FloorCell((y + r) / cellSize), b.middle.y)};
    return b;
}

void ForCircleCells(float x, float y, float radius, float cellSize, Cell mn, Cell mx, const std::function<void(Cell cell, double d2, bool middle)>& fn) {
    const float r = std::isfinite(radius) ? std::max(radius, 0.f) : 0.f;
    const Cell middle{FloorCell(x / cellSize), FloorCell(y / cellSize)};
    const double r2 = static_cast<double>(r) * r;
    for (int cy = mn.y; cy <= mx.y; ++cy) {
        for (int cx = mn.x; cx <= mx.x; ++cx) {
            const double dx = (cx + 0.5) * cellSize - x, dy = (cy + 0.5) * cellSize - y;
            const double d2 = dx * dx + dy * dy;
            const bool isMiddle = cx == middle.x && cy == middle.y;
            if (d2 > r2 && !isMiddle) continue;
            fn({cx, cy}, d2, isMiddle);
        }
    }
}

int StampCount(float dx, float dy, float radius, float cellSize) {
    const float r = std::isfinite(radius) ? std::max(radius, 0.f) : 0.f;
    const float step = std::max(r * 0.3f, cellSize * 0.5f);
    const float d = std::sqrt(dx * dx + dy * dy);
    if (!std::isfinite(d) || !(step > 0)) return 1;
    return std::clamp(static_cast<int>(std::ceil(d / step)), 1, 10000);
}

}  // namespace rm::paint
