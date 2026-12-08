#include "rm_engine/game_x_audio/runtime/AudioZone.h"

#include <algorithm>
#include <cmath>

namespace rm::game_x_audio {

float ZoneWeight(ZoneShape shape, Vec3 local, Vec3 size, float radius, float blend, bool flat) {
    if (!std::isfinite(local.x) || !std::isfinite(local.y) || !std::isfinite(local.z)) return 0.f;
    if (flat) local.z = 0;
    float depth = 0;  // 範囲の中へ入った深さ (外: 負)
    if (shape == ZoneShape::Sphere) {
        const float r = std::max(0.f, std::isfinite(radius) ? radius : 0.f);
        depth = r - std::sqrt(local.x * local.x + local.y * local.y + local.z * local.z);
    } else {
        const float hx = std::max(0.f, size.x) * 0.5f, hy = std::max(0.f, size.y) * 0.5f, hz = std::max(0.f, size.z) * 0.5f;
        depth = std::min(hx - std::abs(local.x), hy - std::abs(local.y));
        if (!flat) depth = std::min(depth, hz - std::abs(local.z));
    }
    if (depth < 0) return 0.f;
    if (!(blend > 0)) return 1.f;
    return std::clamp(depth / blend, 0.f, 1.f);
}

}  // namespace rm::game_x_audio
