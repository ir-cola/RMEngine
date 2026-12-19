#include "rm_engine/game_x_3d/runtime/PhotoLook3D.h"

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rm::game_x_3d {

namespace {

constexpr float kDeg = std::numbers::pi_v<float> / 180.f;

Camera* CameraIn(game_production::Scene& scene, int entity) {
    game_production::SceneEntity* e = scene.Find(entity);
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<Camera>().name) : nullptr;
    return c && c->Known() ? static_cast<Camera*>(c->value.Get()) : nullptr;
}

std::any Keep(const game_production::Scene& scene, int entity) {
    Camera* c = CameraIn(const_cast<game_production::Scene&>(scene), entity);
    return c ? std::any(*c) : std::any{};
}

void Restore(game_production::Scene& scene, int entity, const std::any& kept) {
    const Camera* was = std::any_cast<Camera>(&kept);
    if (Camera* c = CameraIn(scene, entity); c && was) *c = *was;
}

void Look(game_production::Scene& scene, int entity, const std::any& kept, const game_production::PhotoLook& look) {
    const Camera* was = std::any_cast<Camera>(&kept);
    Camera* c = CameraIn(scene, entity);
    if (!c || !was) return;
    c->fieldOfView = PhotoFieldOfView(was->fieldOfView, look.zoom);
    c->orthographicSize = std::max(was->orthographicSize / std::max(look.zoom, 0.01f), 0.001f);
    const Finish* base = FinishOf(was, scene);
    c->ownFinish = true;
    c->finish = PhotoFinish(base ? *base : Finish{}, look);
    c->shake = {};      // (揺れ・向け続けるは止める)
    c->look.on = false;
}

bool Aim(game_production::Scene& scene, int entity, Vec3 forward) {
    game_production::GhostPose pose;
    if (!GhostRead3D(scene, entity, pose)) return false;
    const Vec3 target{pose.position.x + forward.x, pose.position.y + forward.y, pose.position.z + forward.z};
    return TurnToward(scene, entity, target, {0, 1, 0});
}

}  // namespace

float PhotoFieldOfView(float fieldOfView, float zoom) {
    if (!std::isfinite(fieldOfView) || !std::isfinite(zoom) || zoom <= 0) return std::clamp(std::isfinite(fieldOfView) ? fieldOfView : 60.f, 1.f, 179.f);
    // 寄る = 画面の縦に見える幅を 1/zoom に (角度を割るのではなく、tan で)。
    const float half = std::atan(std::tan(std::clamp(fieldOfView, 1.f, 179.f) * 0.5f * kDeg) / zoom);
    return std::clamp(half * 2 / kDeg, 1.f, 179.f);
}

Finish PhotoFinish(const Finish& base, const game_production::PhotoLook& look) {
    Finish f = base;
    f.motionBlur.enabled = false;
    f.exposure = std::clamp(f.exposure + look.exposure, -10.f, 10.f);
    if (look.focus > 0) {
        f.depthOfField.enabled = true;
        f.depthOfField.focusDistance = look.focus;
        f.depthOfField.strength = std::clamp(look.blur, 0.f, 6.f);
    }
    f.color.contrast = std::clamp(f.color.contrast * look.contrast, 0.f, 2.f);
    f.color.saturation = std::clamp(f.color.saturation * look.saturation, 0.f, 2.f);
    f.color.temperature = std::clamp(f.color.temperature + look.temperature, -100.f, 100.f);
    if (look.vignette > 0) f.vignette.intensity = std::max(f.vignette.intensity, std::clamp(look.vignette, 0.f, 1.f));
    if (look.filter == 1) f.color.saturation = 0;  // 白黒
    if (look.filter == 2) {                       // セピア: 白黒に茶色を掛ける
        f.color.saturation = 0;
        f.color.filter = {1.0f, 0.86f, 0.66f, 1.0f};
    }
    if (look != game_production::PhotoLook{}) f.enabled = true;
    return f;
}

const game_production::PhotoSpaceInfo& PhotoSpace3D() {
    static const game_production::PhotoSpaceInfo info{"3d", &Keep, &Restore, &Look, &Aim, nullptr};
    return info;
}

}  // namespace rm::game_x_3d
