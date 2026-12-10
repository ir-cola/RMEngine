// スクリプト API の 2D のカメラの部分 (RM2D.h の rm::Camera2D / RM2DAbi.h の RmCamera2DApi)。RmApi::ctx は
// ゲーム制作 の ScriptWorld (screen: 今のゲーム画面の大きさ)。

#include "rm_engine/game_x_2d/runtime/ScriptCamera2D.h"

#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/sdk/RM2DAbi.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rm::game_x_2d {

namespace {

using game_production::ScriptWorld;

Camera2D* CameraOf(void* ctx, uint64_t id) {
    auto* w = static_cast<ScriptWorld*>(ctx);
    if (!w || !w->scene || id == 0 || id > static_cast<uint64_t>(std::numeric_limits<int>::max())) return nullptr;
    game_production::SceneEntity* e = w->scene->Find(static_cast<int>(id));
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<Camera2D>().name) : nullptr;
    return c && c->Known() ? static_cast<Camera2D*>(c->value.Get()) : nullptr;
}

int Has(void* ctx, uint64_t e) { return CameraOf(ctx, e) ? 1 : 0; }

float Size(void* ctx, uint64_t e) {
    const Camera2D* c = CameraOf(ctx, e);
    return c ? c->size : 0.0f;
}

void SetSize(void* ctx, uint64_t e, float size) {
    if (Camera2D* c = CameraOf(ctx, e); c && std::isfinite(size)) c->size = std::clamp(size, 0.001f, 100000.0f);  // (欄と同じ範囲)
}

int HalfExtentApi(void* ctx, uint64_t e, float out[2]) {
    out[0] = out[1] = 0;
    const Camera2D* c = CameraOf(ctx, e);
    if (!c) return 0;
    const Vec2 screen = static_cast<ScriptWorld*>(ctx)->screen;
    const float aspect = screen.x > 0 && screen.y > 0 ? screen.x / screen.y : 16.0f / 9.0f;
    const Vec2 half = HalfExtent(*c, aspect);
    out[0] = half.x, out[1] = half.y;
    return 1;
}

constexpr RmCamera2DApi kTable{&Has, &Size, &SetSize, &HalfExtentApi};

}  // namespace

const game_production::ScriptApiPart& ScriptCamera2DPart() {
    static const game_production::ScriptApiPart part{RM_PART_CAMERA2D, RM_PART_CAMERA2D_VERSION, &kTable};
    return part;
}

}  // namespace rm::game_x_2d
