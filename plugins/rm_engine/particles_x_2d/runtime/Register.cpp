#include "rm_engine/particles_x_2d/runtime/Register.h"

#include "rm_engine/game_x_2d/runtime/World2D.h"
#include "rm_engine/particles_x_2d/runtime/ParticleDraw2D.h"

namespace rm::particles_x_2d {

void RegisterRuntime(RuntimeRegistry& registry) {
    // 2D の絵に描く: シーンビュー、ゲームビュー、書き出したゲーム。
    static const game_x_2d::WorldDraw2DInfo kDraw{&CreateParticleDraw2D};
    registry.Contribute(game_x_2d::kWorldDraw2DPoint, kDraw);
}

}  // namespace rm::particles_x_2d

RM_RUNTIME_ENTRY(rm_engine, particles_x_2d, rm::particles_x_2d::RegisterRuntime)
