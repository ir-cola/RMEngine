// つなぎ 道 × 2D (docs/PATH.md 4 章): 2D の物を道の口 rm_engine.path.space に差し出す。
//   枠    その物のワールド行列 (親の Transform 2D も含む: game_x_2d::WorldMatrix2D)。X 軸・Y 軸は平面の中、Z 軸は (0, 0, 1)
//   置く  ワールドの位置 (x, y) と前 (+X) の向きから、親から見た Transform 2D の値を作って書く (大きさ・並び順はそのまま)。
//         向きのずれは Z だけ使う (反時計回りが +)
//         円は道の物の X-Y の面 (flat = true)

#include "rm_engine/path_x_2d/runtime/Register.h"

#include "rm_engine/game_x_2d/runtime/ScriptTransform2D.h"
#include "rm_engine/paths/runtime/PathSpace.h"
#include "rm_engine/space2d/runtime/Transform2D.h"

#include <cmath>
#include <numbers>

namespace rm::path_x_2d {

namespace {

using game_production::Scene;

space2d::Transform2D* TransformOf(Scene& scene, int entity) {
    game_production::SceneEntity* e = scene.Find(entity);
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<space2d::Transform2D>().name) : nullptr;
    return c && c->Known() ? static_cast<space2d::Transform2D*>(c->value.Get()) : nullptr;
}

bool Frame(Scene& scene, int entity, path::PathFrame& out) {
    if (!TransformOf(scene, entity)) return false;  // 2D の物ではない
    const space2d::Mat3 m = game_x_2d::WorldMatrix2D(scene, entity);
    out.origin = {m.tx, m.ty, 0};
    out.x = {m.a, m.b, 0};
    out.y = {m.c, m.d, 0};
    out.z = {0, 0, 1};
    return true;
}

bool Place(Scene& scene, int entity, const Vec3& position, const Vec3* face, const Vec3&, const Vec3& offsetDeg) {
    space2d::Transform2D* t = TransformOf(scene, entity);
    if (!t) return false;
    const game_production::SceneEntity* e = scene.Find(entity);
    const space2d::Mat3 world = game_x_2d::WorldMatrix2D(scene, entity);
    const space2d::Mat3 parent = e && e->data.parent != 0 ? game_x_2d::WorldMatrix2D(scene, e->data.parent) : space2d::Mat3{};
    space2d::WorldPlacement2D want = space2d::Decompose(world, t->rotation);
    want.position = {position.x, position.y};
    if (face && (face->x != 0 || face->y != 0)) {
        float degrees = std::atan2(face->y, face->x) * (180.f / std::numbers::pi_v<float>) + (std::isfinite(offsetDeg.z) ? offsetDeg.z : 0.f);
        degrees += 360.f * std::round((want.rotation - degrees) / 360.f);  // (今の値に近いもの: 数字が 360 飛ばない)
        want.rotation = degrees;
    }
    // 並び順は変えない (行列に無い: 親の並び順 0・ワールドの並び順 = 自分のもので、そのまま残る)。
    const int order = t->order;
    want.order = order;
    *t = space2d::FromWorld(*t, parent, 0, want);
    t->order = order;
    return true;
}

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    static const path::PathSpaceInfo kSpace{"2d", true, &Frame, &Place};
    registry.Contribute(path::kPathSpacePoint, kSpace);
}

}  // namespace rm::path_x_2d

RM_RUNTIME_ENTRY(rm_engine, path_x_2d, rm::path_x_2d::RegisterRuntime)
