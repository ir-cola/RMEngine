#include "rm_engine/terrain_x_physics/runtime/Register.h"

#include "rm_engine/physics/runtime/StaticShapes.h"
#include "rm_engine/terrain_x_physics/runtime/TerrainShapes.h"

namespace rm::terrain_x_physics {

void RegisterRuntime(RuntimeRegistry& registry) {
    // 地形の区画の高さの格子を、物理の動かない形に (Play の始めに作り、区画の版が変わったら作り直す)。
    static const physics::StaticShapesInfo kShapes{&CreateTerrainShapes};
    registry.Contribute(physics::kStaticShapesPoint, kShapes);
}

}  // namespace rm::terrain_x_physics

RM_RUNTIME_ENTRY(rm_engine, terrain_x_physics, rm::terrain_x_physics::RegisterRuntime)
