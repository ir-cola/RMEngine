#include "rm_engine/particles_x_2d/runtime/ParticleView2D.h"

#include <cmath>

namespace rm::particles_x_2d {

namespace {

Vec2 Unit(Vec2 v, Vec2 fallback) {
    const float len = std::sqrt(v.x * v.x + v.y * v.y);
    return len > 1e-12f ? Vec2{v.x / len, v.y / len} : fallback;
}

}  // namespace

space3d::Mat4 PlaneWorld(const space2d::Mat3& world) {
    space3d::Mat4 m;  // (m[列][行]。Z の列は (0, 0, 1) のまま)
    m.m[0][0] = world.a, m.m[0][1] = world.b;
    m.m[1][0] = world.c, m.m[1][1] = world.d;
    m.m[3][0] = world.tx, m.m[3][1] = world.ty;
    return m;
}

particles::ViewConstants ParticleView2D(const space2d::Camera2D& camera, const space2d::ScreenRect& viewport) {
    particles::ViewConstants v{};
    const float w = viewport.w > 0 ? viewport.w : 1.f, h = viewport.h > 0 ? viewport.h : 1.f;
    // 平面 -> 画面 (DIP: View2D と同じ 1 か所の式) -> クリップ: x' = 2 (sx - x) / w - 1、y' = 1 - 2 (sy - y) / h。
    const space2d::Mat3 s = space2d::ScreenMatrix(camera, viewport);
    float m[4][4] = {};  // m[列][行] (列優先: シェーダーは mul(ViewProj, v))
    m[0][0] = 2 * s.a / w, m[1][0] = 2 * s.c / w, m[3][0] = 2 * (s.tx - viewport.x) / w - 1;
    m[0][1] = -2 * s.b / h, m[1][1] = -2 * s.d / h, m[3][1] = 1 - 2 * (s.ty - viewport.y) / h;
    m[2][2] = 0.5f / kDepthRange, m[3][2] = 0.5f;
    m[3][3] = 1;
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) v.viewProj[c * 4 + r] = m[c][r];
    }
    // 画面の右 (1, 0) と上 (0, -1) を、平面の向きに戻す (画面の行列の回転と拡大の逆)。
    const float det = s.a * s.d - s.b * s.c;
    Vec2 right{1, 0}, up{0, 1};
    if (std::fabs(det) > 1e-20f) {
        right = Unit({s.d / det, -s.b / det}, right);
        up = Unit({s.c / det, -s.a / det}, up);
    }
    v.right[0] = right.x, v.right[1] = right.y;
    v.up[0] = up.x, v.up[1] = up.y;
    const Vec2 center = space2d::ToWorld(camera, viewport, {viewport.x + w * 0.5f, viewport.y + h * 0.5f});
    v.eye[0] = center.x, v.eye[1] = center.y, v.eye[2] = kDepthRange * 10;
    return v;
}

space2d::DrawKey ParticleDrawKey(const game_x_2d::Placed2D& placed, const game_x_particles::ParticleSystem& system) {
    return {placed.order, system.order, placed.tree, false, 0};
}

}  // namespace rm::particles_x_2d
