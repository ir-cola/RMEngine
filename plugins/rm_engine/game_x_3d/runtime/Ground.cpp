#include "rm_engine/game_x_3d/runtime/Ground.h"

namespace rm::game_x_3d {

bool HasGround(const RuntimeRegistry* registry) {
    if (!registry) return false;
    for (const auto& c : registry->Contributions<GroundInfo>(kGroundPoint)) {
        if (c.item->at) return true;
    }
    return false;
}

void GroundAt(const RuntimeRegistry* registry, const game_production::Scene& scene, const game_production::AssetAccess* assets,
              std::span<const Vec2> xz, std::span<std::optional<GroundHere>> out) {
    for (auto& o : out) o.reset();
    if (!registry || out.size() != xz.size()) return;
    for (const auto& c : registry->Contributions<GroundInfo>(kGroundPoint)) {
        if (c.item->at) c.item->at(scene, assets, xz, out);
    }
}

std::optional<GroundHere> GroundAt(const RuntimeRegistry* registry, const game_production::Scene& scene, const game_production::AssetAccess* assets,
                                   float x, float z) {
    const Vec2 p[1] = {{x, z}};
    std::optional<GroundHere> out[1];
    GroundAt(registry, scene, assets, p, out);
    return out[0];
}

}  // namespace rm::game_x_3d
