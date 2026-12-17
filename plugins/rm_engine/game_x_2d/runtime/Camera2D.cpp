#include "rm_engine/game_x_2d/runtime/Camera2D.h"

#include "rm_engine/game_production/runtime/LocalTime.h"
#include "rm_engine/game_production/runtime/Systems.h"

#include <algorithm>

namespace rm::game_x_2d {

space2d::Camera2D ViewOf(const Camera2D& camera, const space2d::Mat3& world, float viewHeight) {
    space2d::Camera2D view;
    view.center = space2d::TransformPoint(world, {0, 0});
    view.rotation = CameraRotation(world);
    // (kMinZoom はエディターのビューで縮小するときの下限: ここでは切らない。切ると、小さいゲームビューでは
    //  書き出したゲームより狭く映る。0 で割らないよう、ごく小さい所で止めるだけ)
    view.zoom = std::clamp(viewHeight * 0.5f / std::max(camera.size, 1e-3f), 1e-6f, space2d::kMaxZoom);
    // 揺れ: 映すときだけ場所と回転をずらす (Transform 2D は変えない)。
    const game_production::ShakeOffset o = game_production::ShakeOffsetOf(camera.shake);
    view.center = {view.center.x + o.move.x, view.center.y + o.move.y};
    view.rotation += o.turnDegrees.z;
    return view;
}

float CameraRotation(const space2d::Mat3& world) {
    // (反転していれば左右を戻してから分ける: X 軸 = 元の Y 軸の右)
    return space2d::Decompose(space2d::Determinant(world) < 0 ? world * space2d::Scaling({-1, 1}) : world).rotation;
}

Vec2 HalfExtent(const Camera2D& camera, float aspect) {
    const float h = std::max(camera.size, 1e-3f);
    return {h * std::max(aspect, 1e-3f), h};
}

Color BackgroundOf(const Camera2D& camera, Color gameBackground) { return camera.ownBackground ? camera.background : gameBackground; }

void RunCamera2DShake(game_production::SystemContext& ctx) {
    // ヒットストップの揺れの頼み (rm::HitStop の cameraShake): 今のゲームのカメラに。
    const game_production::LocalTimes* local = game_production::FindLocalTimes(ctx.scene);
    const auto& ask = local ? local->ShakeAsk() : std::optional<game_production::CameraShakeAsk>{};
    game_production::ForEachComponent(ctx.scene, reflect::TypeOf<Camera2D>().name, [&](game_production::SceneEntity& e, game_production::Component& c) {
        if (ask && static_cast<uint64_t>(e.data.id) == ctx.camera) game_production::StartShake(static_cast<Camera2D*>(c.value.Get())->shake, ask->strength, ask->seconds);
        game_production::AdvanceShake(static_cast<Camera2D*>(c.value.Get())->shake, ctx.dt);
    });
}

}  // namespace rm::game_x_2d
