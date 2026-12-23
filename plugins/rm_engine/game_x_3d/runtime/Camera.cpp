#include "rm_engine/game_x_3d/runtime/Camera.h"

#include "rm_engine/game_production/runtime/LocalTime.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/space3d/runtime/View.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace rm::game_x_3d {

namespace {

// 描ける範囲の near と far: near > 0、far は near より遠く。
std::pair<float, float> Clip(const Camera& c) {
    const float nearZ = std::max(c.nearClip, 0.0001f);
    return {nearZ, std::max(c.farClip, nearZ * 1.001f + 0.001f)};
}

}  // namespace

space3d::Mat4 ProjectionOf(const Camera& camera, float aspect) {
    const float a = std::max(aspect, 1e-4f);
    const auto [nearZ, farZ] = Clip(camera);
    if (camera.projection == CameraProjection::Orthographic) {
        const float h = std::max(camera.orthographicSize, 1e-4f);
        return space3d::Orthographic(-h * a, h * a, -h, h, nearZ, farZ);
    }
    return space3d::Perspective(std::clamp(camera.fieldOfView, 1.f, 179.f), a, nearZ, farZ);
}

Camera ShownNear(const Camera& camera, float farthest) {
    Camera c = camera;
    const auto [nearZ, farZ] = Clip(camera);
    c.nearClip = nearZ;
    c.farClip = std::max(std::min(farZ, farthest), nearZ * 1.001f + 0.001f);
    return c;
}

Color BackgroundOf(const Camera& camera, Color gameBackground) { return camera.ownBackground ? camera.background : gameBackground; }

space3d::Mat4 SeenFrom(const Camera& camera, const space3d::Mat4& world) {
    const game_production::ShakeOffset o = game_production::ShakeOffsetOf(camera.shake);
    if (o.move.x == 0 && o.move.y == 0 && o.move.z == 0 && o.turnDegrees.x == 0 && o.turnDegrees.y == 0 && o.turnDegrees.z == 0) return world;
    // カメラ自身の軸に沿って (大きさを付けたカメラでも、ずれは単位のまま)。
    auto axis = [&](int c) {
        const float l = std::sqrt(world.m[c][0] * world.m[c][0] + world.m[c][1] * world.m[c][1] + world.m[c][2] * world.m[c][2]);
        return l > 1e-6f ? l : 1.f;
    };
    space3d::Transform t;
    t.position = {o.move.x / axis(0), o.move.y / axis(1), o.move.z / axis(2)};
    t.rotation = o.turnDegrees;
    return space3d::WorldMatrix(world, t);
}

void RunCameraMotion(game_production::SystemContext& ctx) {
    // ヒットストップの揺れの頼み (rm::HitStop の cameraShake): 今のゲームのカメラに。
    const game_production::LocalTimes* local = game_production::FindLocalTimes(ctx.scene);
    const auto& ask = local ? local->ShakeAsk() : std::optional<game_production::CameraShakeAsk>{};
    game_production::ForEachComponent(ctx.scene, reflect::TypeOf<Camera>().name, [&](game_production::SceneEntity& e, game_production::Component& c) {
        Camera& cam = *static_cast<Camera*>(c.value.Get());
        if (ask && static_cast<uint64_t>(e.data.id) == ctx.camera) game_production::StartShake(cam.shake, ask->strength, ask->seconds);
        game_production::AdvanceShake(cam.shake, ctx.dt);
        if (!cam.look.on) return;
        Vec3 target = cam.look.point;
        if (cam.look.target != 0) {
            if (!ctx.scene.Find(cam.look.target)) {
                cam.look = {};  // (追う物が消えた: やめる)
                return;
            }
            const space3d::Mat4 w = WorldMatrixOf(ctx.scene, cam.look.target);
            target = {w.m[3][0], w.m[3][1], w.m[3][2]};
        }
        TurnToward(ctx.scene, e.data.id, target, {0, 1, 0});
    });
}

}  // namespace rm::game_x_3d
