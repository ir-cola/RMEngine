#include "rm_engine/climate_x_3d/runtime/Register.h"

#include "rm_engine/climate/runtime/ClimateGround.h"
#include "rm_engine/game_x_3d/runtime/Ground.h"

#include <vector>

namespace rm::climate_x_3d {

namespace {

void GroundHeights(const RuntimeRegistry* registry, const game_production::Scene& scene, const game_production::AssetAccess* assets,
                   std::span<const Vec2> xz, std::span<std::optional<float>> out) {
    if (!game_x_3d::HasGround(registry)) return;
    std::vector<std::optional<game_x_3d::GroundHere>> ground(xz.size());
    game_x_3d::GroundAt(registry, scene, assets, xz, ground);
    for (size_t i = 0; i < ground.size() && i < out.size(); ++i) {
        if (ground[i] && (!out[i] || *out[i] < ground[i]->height)) out[i] = ground[i]->height;
    }
}

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    static const climate::ClimateGroundInfo kGround{&GroundHeights};
    registry.Contribute(climate::kClimateGroundPoint, kGround);
}

}  // namespace rm::climate_x_3d

RM_RUNTIME_ENTRY(rm_engine, climate_x_3d, rm::climate_x_3d::RegisterRuntime)
