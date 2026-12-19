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

std::optional<uint64_t> GroundStamp(const RuntimeRegistry* registry, const game_production::Scene& scene, const game_production::AssetAccess* assets) {
    if (!registry) return std::nullopt;
    uint64_t stamp = 0x6A09E667F3BCC909ull;
    bool any = false;
    for (const auto& c : registry->Contributions<GroundInfo>(kGroundPoint)) {
        if (!c.item->at) continue;
        if (!c.item->stamp) return std::nullopt;
        stamp = (stamp ^ c.item->stamp(scene, assets)) * 0x100000001B3ull;
        any = true;
    }
    if (!any) return std::nullopt;
    return stamp;
}

std::optional<GroundHere> GroundAt(const RuntimeRegistry* registry, const game_production::Scene& scene, const game_production::AssetAccess* assets,
                                   float x, float z) {
    const Vec2 p[1] = {{x, z}};
    std::optional<GroundHere> out[1];
    GroundAt(registry, scene, assets, p, out);
    return out[0];
}

}  // namespace rm::game_x_3d
