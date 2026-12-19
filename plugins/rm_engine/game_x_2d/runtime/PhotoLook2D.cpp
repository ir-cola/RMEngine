#include "rm_engine/game_x_2d/runtime/PhotoLook2D.h"

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"

#include <algorithm>
#include <cmath>

namespace rm::game_x_2d {

namespace {

Camera2D* CameraIn(game_production::Scene& scene, int entity) {
    game_production::SceneEntity* e = scene.Find(entity);
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<Camera2D>().name) : nullptr;
    return c && c->Known() ? static_cast<Camera2D*>(c->value.Get()) : nullptr;
}

std::any Keep(const game_production::Scene& scene, int entity) {
    Camera2D* c = CameraIn(const_cast<game_production::Scene&>(scene), entity);
    return c ? std::any(*c) : std::any{};
}

void Restore(game_production::Scene& scene, int entity, const std::any& kept) {
    const Camera2D* was = std::any_cast<Camera2D>(&kept);
    if (Camera2D* c = CameraIn(scene, entity); c && was) *c = *was;
}

void Look(game_production::Scene& scene, int entity, const std::any& kept, const game_production::PhotoLook& look) {
    const Camera2D* was = std::any_cast<Camera2D>(&kept);
    Camera2D* c = CameraIn(scene, entity);
    if (!c || !was) return;
    c->size = std::max(was->size / std::max(look.zoom, 0.01f), 0.001f);
    c->shake = {};
}

float Unit(const std::any& kept) {
    const Camera2D* was = std::any_cast<Camera2D>(&kept);
    return was && std::isfinite(was->size) ? std::max(was->size, 0.001f) : 1.0f;
}

}  // namespace

const game_production::PhotoSpaceInfo& PhotoSpace2D() {
    static const game_production::PhotoSpaceInfo info{"2d", &Keep, &Restore, &Look, nullptr, &Unit};
    return info;
}

}  // namespace rm::game_x_2d
