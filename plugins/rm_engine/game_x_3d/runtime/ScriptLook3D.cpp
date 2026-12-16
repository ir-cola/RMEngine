// スクリプト API の 3D の見た目の部分 (RM3DAbi.h の RmCamera3DApi / RmLight3DApi) と、メッシュの色 (rm::Object::SetColor)。
// RmApi::ctx はゲーム制作の ScriptWorld (scene: 遊んでいるシーン、screen: 今のゲームの画面)。値は Play のシーンのもの。

#include "rm_engine/game_x_3d/runtime/ScriptLook3D.h"

#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/Light.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/game_x_3d/runtime/sdk/RM3DAbi.h"
#include "rm_engine/space3d/runtime/View.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rm::game_x_3d {

namespace {

using game_production::ScriptWorld;

game_production::SceneEntity* EntityOf(void* ctx, uint64_t id) {
    auto* w = static_cast<ScriptWorld*>(ctx);
    if (!w || !w->scene || id == 0 || id > static_cast<uint64_t>(std::numeric_limits<int>::max())) return nullptr;
    return w->scene->Find(static_cast<int>(id));
}

template <class T>
T* PartOf(void* ctx, uint64_t id) {
    game_production::SceneEntity* e = EntityOf(ctx, id);
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}

// 数でない値は捨て、欄の範囲 (インスペクターと同じ) に収める。
bool Clamped(float v, float lo, float hi, float& out) {
    if (!std::isfinite(v)) return false;
    out = std::clamp(v, lo, hi);
    return true;
}
float Unit(float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 1.f; }
Color ColorFrom(const float c[4]) { return {Unit(c[0]), Unit(c[1]), Unit(c[2]), Unit(c[3])}; }
void Put(Color c, float out[4]) { out[0] = c.r, out[1] = c.g, out[2] = c.b, out[3] = c.a; }

// --- カメラ ------------------------------------------------------------------------------------------------

int CamHas(void* ctx, uint64_t e) { return PartOf<Camera>(ctx, e) ? 1 : 0; }

float CamGet(void* ctx, uint64_t e, int which) {
    const Camera* c = PartOf<Camera>(ctx, e);
    if (!c) return 0;
    switch (which) {
    case RM_CAMERA3D_FIELD_OF_VIEW: return c->fieldOfView;
    case RM_CAMERA3D_ORTHO_SIZE: return c->orthographicSize;
    case RM_CAMERA3D_NEAR: return c->nearClip;
    case RM_CAMERA3D_FAR: return c->farClip;
    default: return 0;
    }
}

void CamSet(void* ctx, uint64_t e, int which, float v) {
    Camera* c = PartOf<Camera>(ctx, e);
    if (!c) return;
    switch (which) {
    case RM_CAMERA3D_FIELD_OF_VIEW: Clamped(v, 1.f, 179.f, c->fieldOfView); break;
    case RM_CAMERA3D_ORTHO_SIZE: Clamped(v, 0.001f, 100000.f, c->orthographicSize); break;
    case RM_CAMERA3D_NEAR: Clamped(v, 0.001f, 100000.f, c->nearClip); break;
    case RM_CAMERA3D_FAR: Clamped(v, 0.01f, 1000000.f, c->farClip); break;
    default: break;
    }
}

int CamOrthographic(void* ctx, uint64_t e) {
    const Camera* c = PartOf<Camera>(ctx, e);
    return c && c->projection == CameraProjection::Orthographic ? 1 : 0;
}

void CamSetOrthographic(void* ctx, uint64_t e, int on) {
    if (Camera* c = PartOf<Camera>(ctx, e)) c->projection = on ? CameraProjection::Orthographic : CameraProjection::Perspective;
}

int CamBackground(void* ctx, uint64_t e, float out[4]) {
    const Camera* c = PartOf<Camera>(ctx, e);
    if (!c) return 0;
    Put(c->background, out);
    return c->ownBackground ? 1 : 0;
}

void CamSetBackground(void* ctx, uint64_t e, const float color[4]) {
    if (Camera* c = PartOf<Camera>(ctx, e)) {
        c->background = ColorFrom(color);
        c->ownBackground = true;
    }
}

void CamUseGameBackground(void* ctx, uint64_t e) {
    if (Camera* c = PartOf<Camera>(ctx, e)) c->ownBackground = false;
}

void CamShake(void* ctx, uint64_t e, float strength, float seconds) {
    if (Camera* c = PartOf<Camera>(ctx, e)) game_production::StartShake(c->shake, strength, seconds);
}

void CamStopShake(void* ctx, uint64_t e) {
    if (Camera* c = PartOf<Camera>(ctx, e)) game_production::StopShake(c->shake);
}

float CamShaking(void* ctx, uint64_t e) {
    const Camera* c = PartOf<Camera>(ctx, e);
    return c ? game_production::ShakeAmount(c->shake) : 0.f;
}

void CamKeepLooking(void* ctx, uint64_t e, uint64_t target, const float point[3]) {
    Camera* c = PartOf<Camera>(ctx, e);
    if (!c) return;
    if (target != 0) {
        if (!EntityOf(ctx, target) || target == e) return;  // (無い物・自分自身は向けない)
        c->look = {true, static_cast<int>(target), {0, 0, 0}};
    } else {
        if (!std::isfinite(point[0]) || !std::isfinite(point[1]) || !std::isfinite(point[2])) return;
        c->look = {true, 0, {point[0], point[1], point[2]}};
    }
    // (すぐに向ける: 呼んだフレームから向いている。その後はシステムが毎フレーム)
    Vec3 to = c->look.point;
    if (c->look.target != 0) {
        const space3d::Mat4 w = WorldMatrixOf(*static_cast<ScriptWorld*>(ctx)->scene, c->look.target);
        to = {w.m[3][0], w.m[3][1], w.m[3][2]};
    }
    TurnToward(*static_cast<ScriptWorld*>(ctx)->scene, static_cast<int>(e), to, {0, 1, 0});
}

void CamStopLooking(void* ctx, uint64_t e) {
    if (Camera* c = PartOf<Camera>(ctx, e)) c->look = {};
}

int CamLooking(void* ctx, uint64_t e) {
    const Camera* c = PartOf<Camera>(ctx, e);
    return c && c->look.on ? 1 : 0;
}

// カメラの view と projection (ゲームの画面の形で。揺れは含めない)。
bool ViewOf(void* ctx, uint64_t e, space3d::Mat4& view, space3d::Mat4& projection, Vec2& screen) {
    const Camera* c = PartOf<Camera>(ctx, e);
    if (!c) return false;
    auto& w = *static_cast<ScriptWorld*>(ctx);
    screen = {std::max(w.screen.x, 1.f), std::max(w.screen.y, 1.f)};
    view = space3d::ViewFromWorld(WorldMatrixOf(*w.scene, static_cast<int>(e)));
    projection = ProjectionOf(*c, screen.x / screen.y);
    return true;
}

int CamWorldToScreen(void* ctx, uint64_t e, const float world[3], float out[3]) {
    out[0] = out[1] = out[2] = 0;
    space3d::Mat4 view, projection;
    Vec2 screen;
    if (!ViewOf(ctx, e, view, projection, screen)) return 0;
    const Vec3 p{world[0], world[1], world[2]};
    const Vec3 eye = space3d::TransformPoint(view, p);  // (カメラから見た所: +Z が前)
    const std::optional<Vec3> ndc = space3d::ProjectToNdc(projection * view, p);
    if (!ndc || !(eye.z > 0)) return 0;
    out[0] = (ndc->x + 1.f) * 0.5f * screen.x;
    out[1] = (1.f - ndc->y) * 0.5f * screen.y;
    out[2] = eye.z;
    return 1;
}

int CamScreenRay(void* ctx, uint64_t e, const float at[2], float origin[3], float direction[3]) {
    space3d::Mat4 view, projection;
    Vec2 screen;
    if (!ViewOf(ctx, e, view, projection, screen)) return 0;
    const std::optional<space3d::Mat4> inv = space3d::Inverse(projection * view);
    if (!inv || !std::isfinite(at[0]) || !std::isfinite(at[1])) return 0;
    const space3d::Ray ray = space3d::ScreenRay(*inv, at[0] / screen.x * 2.f - 1.f, 1.f - at[1] / screen.y * 2.f);
    origin[0] = ray.origin.x, origin[1] = ray.origin.y, origin[2] = ray.origin.z;
    direction[0] = ray.dir.x, direction[1] = ray.dir.y, direction[2] = ray.dir.z;
    return 1;
}

constexpr RmCamera3DApi kCamera{&CamHas,       &CamGet,          &CamSet,         &CamOrthographic, &CamSetOrthographic,
                                &CamBackground, &CamSetBackground, &CamUseGameBackground, &CamShake, &CamStopShake,
                                &CamShaking,   &CamKeepLooking,  &CamStopLooking, &CamLooking,      &CamWorldToScreen,
                                &CamScreenRay};

// --- 光 --------------------------------------------------------------------------------------------------

int LightHas(void* ctx, uint64_t e) { return PartOf<Light>(ctx, e) ? 1 : 0; }

int LightKindOf(void* ctx, uint64_t e) {
    const Light* l = PartOf<Light>(ctx, e);
    return l ? static_cast<int>(l->kind) : 0;
}

void LightSetKind(void* ctx, uint64_t e, int kind) {
    Light* l = PartOf<Light>(ctx, e);
    if (!l || kind < 0 || kind > static_cast<int>(LightKind::Spot)) return;
    l->kind = static_cast<LightKind>(kind);
}

int LightColor(void* ctx, uint64_t e, float out[4]) {
    const Light* l = PartOf<Light>(ctx, e);
    if (!l) return 0;
    Put(l->color, out);
    return 1;
}

void LightSetColor(void* ctx, uint64_t e, const float color[4]) {
    if (Light* l = PartOf<Light>(ctx, e)) l->color = ColorFrom(color);
}

float LightGet(void* ctx, uint64_t e, int which) {
    const Light* l = PartOf<Light>(ctx, e);
    if (!l) return 0;
    switch (which) {
    case RM_LIGHT3D_INTENSITY: return l->intensity;
    case RM_LIGHT3D_RANGE: return l->range;
    case RM_LIGHT3D_SPOT_ANGLE: return l->spotAngle;
    default: return 0;
    }
}

void LightSet(void* ctx, uint64_t e, int which, float v) {
    Light* l = PartOf<Light>(ctx, e);
    if (!l) return;
    switch (which) {
    case RM_LIGHT3D_INTENSITY: Clamped(v, 0.f, 100.f, l->intensity); break;
    case RM_LIGHT3D_RANGE: Clamped(v, 0.01f, 100000.f, l->range); break;
    case RM_LIGHT3D_SPOT_ANGLE: Clamped(v, 1.f, 179.f, l->spotAngle); break;
    default: break;
    }
}

int LightEnabled(void* ctx, uint64_t e) {
    const Light* l = PartOf<Light>(ctx, e);
    return l && l->enabled ? 1 : 0;
}

void LightSetEnabled(void* ctx, uint64_t e, int on) {
    if (Light* l = PartOf<Light>(ctx, e)) l->enabled = on != 0;
}

int LightShadows(void* ctx, uint64_t e) {
    const Light* l = PartOf<Light>(ctx, e);
    return l && l->castShadows ? 1 : 0;
}

void LightSetShadows(void* ctx, uint64_t e, int on) {
    if (Light* l = PartOf<Light>(ctx, e)) l->castShadows = on != 0;
}

constexpr RmLight3DApi kLight{&LightHas, &LightKindOf, &LightSetKind,    &LightColor,   &LightSetColor,  &LightGet,
                              &LightSet, &LightEnabled, &LightSetEnabled, &LightShadows, &LightSetShadows};

// --- メッシュの色 (rm::Object) ----------------------------------------------------------------------------

const MeshRenderer* MeshIn(const game_production::Scene& scene, int entity) {
    const game_production::SceneEntity* e = scene.Find(entity);
    const game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<MeshRenderer>().name) : nullptr;
    return c && c->Known() ? static_cast<const MeshRenderer*>(c->value.Get()) : nullptr;
}

bool ReadMeshColor(const game_production::Scene& scene, int entity, Color& out) {
    const MeshRenderer* m = MeshIn(scene, entity);
    if (!m) return false;
    out = m->color;
    return true;
}

bool WriteMeshColor(game_production::Scene& scene, int entity, Color color) {
    game_production::SceneEntity* e = scene.Find(entity);
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<MeshRenderer>().name) : nullptr;
    MeshRenderer* m = c && c->Known() ? static_cast<MeshRenderer*>(c->value.Get()) : nullptr;
    if (!m) return false;
    m->color = color;
    return true;
}

}  // namespace

const game_production::ScriptApiPart& ScriptCamera3DPart() {
    static const game_production::ScriptApiPart part{RM_PART_CAMERA3D, RM_PART_CAMERA3D_VERSION, &kCamera};
    return part;
}

const game_production::ScriptApiPart& ScriptLight3DPart() {
    static const game_production::ScriptApiPart part{RM_PART_LIGHT3D, RM_PART_LIGHT3D_VERSION, &kLight};
    return part;
}

const game_production::ObjectColorInfo& MeshColorInfo() {
    static const game_production::ObjectColorInfo info{"3d", &ReadMeshColor, &WriteMeshColor};
    return info;
}

}  // namespace rm::game_x_3d
