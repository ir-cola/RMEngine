// スクリプト API の 2D のカメラの部分 (RM2D.h の rm::Camera2D / RM2DAbi.h の RmCamera2DApi)。RmApi::ctx は
// ゲーム制作 の ScriptWorld (screen: 今のゲーム画面の大きさ)。

#include "rm_engine/game_x_2d/runtime/ScriptCamera2D.h"

#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/ScriptTransform2D.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/game_x_2d/runtime/sdk/RM2DAbi.h"
#include "rm_engine/space2d/runtime/View2D.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <type_traits>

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

// --- 版 2 ------------------------------------------------------------------------------------------------

float Unit(float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 1.f; }

int Background(void* ctx, uint64_t e, float out[4]) {
    const Camera2D* c = CameraOf(ctx, e);
    if (!c) return 0;
    out[0] = c->background.r, out[1] = c->background.g, out[2] = c->background.b, out[3] = c->background.a;
    return c->ownBackground ? 1 : 0;
}

void SetBackground(void* ctx, uint64_t e, const float color[4]) {
    if (Camera2D* c = CameraOf(ctx, e)) {
        c->background = {Unit(color[0]), Unit(color[1]), Unit(color[2]), Unit(color[3])};
        c->ownBackground = true;
    }
}

void UseGameBackground(void* ctx, uint64_t e) {
    if (Camera2D* c = CameraOf(ctx, e)) c->ownBackground = false;
}

void Shake(void* ctx, uint64_t e, float strength, float seconds) {
    if (Camera2D* c = CameraOf(ctx, e)) game_production::StartShake(c->shake, strength, seconds);
}

void StopShake(void* ctx, uint64_t e) {
    if (Camera2D* c = CameraOf(ctx, e)) game_production::StopShake(c->shake);
}

float Shaking(void* ctx, uint64_t e) {
    const Camera2D* c = CameraOf(ctx, e);
    return c ? game_production::ShakeAmount(c->shake) : 0.f;
}

// カメラが今のゲームの画面全体に映すときの見え方 (揺れは含めない)。
bool ScreenView(void* ctx, uint64_t e, space2d::Camera2D& view, space2d::ScreenRect& rect) {
    const Camera2D* c = CameraOf(ctx, e);
    if (!c) return false;
    auto& w = *static_cast<ScriptWorld*>(ctx);
    rect = {0, 0, std::max(w.screen.x, 1.f), std::max(w.screen.y, 1.f)};
    Camera2D still = *c;
    still.shake = {};
    view = ViewOf(still, WorldMatrix2D(*w.scene, static_cast<int>(e)), rect.h);
    return true;
}

int WorldToScreen(void* ctx, uint64_t e, const float world[2], float out[2]) {
    out[0] = out[1] = 0;
    space2d::Camera2D view;
    space2d::ScreenRect rect;
    if (!ScreenView(ctx, e, view, rect) || !std::isfinite(world[0]) || !std::isfinite(world[1])) return 0;
    const Vec2 p = space2d::ToScreen(view, rect, {world[0], world[1]});
    out[0] = p.x, out[1] = p.y;
    return 1;
}

int ScreenToWorld(void* ctx, uint64_t e, const float screen[2], float out[2]) {
    out[0] = out[1] = 0;
    space2d::Camera2D view;
    space2d::ScreenRect rect;
    if (!ScreenView(ctx, e, view, rect) || !std::isfinite(screen[0]) || !std::isfinite(screen[1])) return 0;
    const Vec2 p = space2d::ToWorld(view, rect, {screen[0], screen[1]});
    out[0] = p.x, out[1] = p.y;
    return 1;
}

constexpr RmCamera2DApi2 kTable2{kTable, &Background, &SetBackground, &UseGameBackground, &Shake, &StopShake, &Shaking, &WorldToScreen, &ScreenToWorld};

// --- スプライトの色 (rm::Object) ----------------------------------------------------------------------------

template <class Scene>
auto SpriteIn(Scene& scene, int entity) {
    auto* e = scene.Find(entity);
    auto* c = e ? e->FindComponent(reflect::TypeOf<Sprite>().name) : nullptr;
    using Out = std::conditional_t<std::is_const_v<Scene>, const Sprite*, Sprite*>;
    return c && c->Known() ? static_cast<Out>(c->value.Get()) : static_cast<Out>(nullptr);
}

bool ReadSpriteColor(const game_production::Scene& scene, int entity, Color& out) {
    const Sprite* s = SpriteIn(scene, entity);
    if (!s) return false;
    out = s->color;
    return true;
}

bool WriteSpriteColor(game_production::Scene& scene, int entity, Color color) {
    Sprite* s = SpriteIn(scene, entity);
    if (!s) return false;
    s->color = color;
    return true;
}

}  // namespace

const game_production::ScriptApiPart& ScriptCamera2DPart() {
    static const game_production::ScriptApiPart part{RM_PART_CAMERA2D, RM_PART_CAMERA2D_VERSION, &kTable};
    return part;
}

const game_production::ScriptApiPart& ScriptCamera2DPart2() {
    static const game_production::ScriptApiPart part{RM_PART_CAMERA2D, RM_PART_CAMERA2D_VERSION2, &kTable2};
    return part;
}

const game_production::ObjectColorInfo& SpriteColorInfo() {
    static const game_production::ObjectColorInfo info{"2d", &ReadSpriteColor, &WriteSpriteColor};
    return info;
}

}  // namespace rm::game_x_2d
