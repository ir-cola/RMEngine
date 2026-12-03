#include "rm_engine/game_x_terrain/runtime/ScriptTerrain.h"

#include "rm_engine/game_x_terrain/runtime/TerrainGround.h"
#include "rm_engine/game_x_terrain/runtime/sdk/RMTerrainAbi.h"

#include <cmath>

namespace rm::game_x_terrain {

namespace {

using game_production::ScriptWorld;

int GroundAt(void* ctx, const float at[3], float* height, float normal[3]) {
    const ScriptWorld& w = *static_cast<const ScriptWorld*>(ctx);
    if (!w.scene || !at || !std::isfinite(at[0]) || !std::isfinite(at[2])) return 0;
    TerrainStore::Reader read;
    if (w.asset) read = [&w](const AssetRef& ref) { return w.asset(ref); };
    const std::vector<PlacedTerrain> terrains = PlacedTerrains(*w.scene, read);
    const auto g = TerrainGroundAt(terrains, at[0], at[2]);
    if (!g) return 0;
    if (height) *height = g->height;
    if (normal) {
        normal[0] = g->normal.x;
        normal[1] = g->normal.y;
        normal[2] = g->normal.z;
    }
    return 1;
}

constexpr RmTerrainApi kTable{&GroundAt};

}  // namespace

const game_production::ScriptApiPart& ScriptTerrainPart() {
    static const game_production::ScriptApiPart part{RM_PART_TERRAIN, RM_PART_TERRAIN_VERSION, &kTable};
    return part;
}

}  // namespace rm::game_x_terrain
