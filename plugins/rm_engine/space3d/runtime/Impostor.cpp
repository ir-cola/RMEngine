#include "rm_engine/space3d/runtime/Impostor.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rm::space3d {

BoardShape BoardShapeOf(Vec3 min, Vec3 max) {
    BoardShape b;
    b.radius = std::max({std::fabs(min.x), std::fabs(max.x), std::fabs(min.z), std::fabs(max.z), 0.01f});
    b.bottom = std::min(min.y, max.y);
    b.top = std::max({min.y, max.y, b.bottom + 0.01f});
    return b;
}

Vec3 BoardDirection(int k, int directions) {
    const float a = 2.f * std::numbers::pi_v<float> * static_cast<float>(k) / static_cast<float>(std::max(directions, 1));
    return {std::sin(a), 0.f, std::cos(a)};
}

int BoardCell(float yaw, float toEyeX, float toEyeZ, int directions) {
    if (directions < 1) return 0;
    if (!(std::fabs(toEyeX) + std::fabs(toEyeZ) > 1e-6f)) toEyeZ = 1;
    // ワールド -> 置いた木の空間 (BundlePlace の回し方 x' = c x + s z、z' = -s x + c z の逆)。
    const float c = std::cos(yaw), s = std::sin(yaw);
    const float lx = c * toEyeX - s * toEyeZ, lz = s * toEyeX + c * toEyeZ;
    const float step = 2.f * std::numbers::pi_v<float> / static_cast<float>(directions);
    const int k = static_cast<int>(std::lround(std::atan2(lx, lz) / step));
    return ((k % directions) + directions) % directions;
}

MeshData BoardQuad() {
    MeshData m;
    const Vec3 n{0, 0, -1};
    m.vertices = {{{-1, 0, 0}, n, {0, 1}}, {{1, 0, 0}, n, {1, 1}}, {{1, 1, 0}, n, {1, 0}}, {{-1, 1, 0}, n, {0, 0}}};
    m.indices = {0, 2, 1, 0, 3, 2};  // (どちらから見ても描く板だが、表は -Z から見て反時計回り)
    m.min = {-1, 0, 0};
    m.max = {1, 1, 0};
    m.parts = {{0, 6, 0}};
    return m;
}

}  // namespace rm::space3d
