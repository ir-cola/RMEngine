#include "rm_engine/space2d/editor/Grid2D.h"

#include "editor/widgets/Theme.h"

#include <cmath>

namespace rm::space2d {

namespace theme = editor::theme;

void AddGridLines(const Camera2D& camera, const ScreenRect& viewport, std::vector<Line2D>& out) {
    const GridStep g = GridFor(camera.zoom);
    const Vec2 mn = ToWorld(camera, viewport, {viewport.x, viewport.y + viewport.h});
    const Vec2 mx = ToWorld(camera, viewport, {viewport.x + viewport.w, viewport.y});
    const long long x0 = static_cast<long long>(std::floor(mn.x / g.step)), x1 = static_cast<long long>(std::ceil(mx.x / g.step));
    const long long y0 = static_cast<long long>(std::floor(mn.y / g.step)), y1 = static_cast<long long>(std::ceil(mx.y / g.step));
    if (x1 - x0 > 2000 || y1 - y0 > 2000) return;  // (GridFor の刻みならありえない。念のための守り)
    for (long long i = x0; i <= x1; ++i) {
        const float x = static_cast<float>(i) * g.step;
        out.push_back({{x, mn.y}, {x, mx.y}, i % g.major == 0 ? theme::SceneGridMajor() : theme::SceneGrid(), 1.f});
    }
    for (long long i = y0; i <= y1; ++i) {
        const float y = static_cast<float>(i) * g.step;
        out.push_back({{mn.x, y}, {mx.x, y}, i % g.major == 0 ? theme::SceneGridMajor() : theme::SceneGrid(), 1.f});
    }
}

}  // namespace rm::space2d
