// つなぎ 道 × 3D (docs/PATH.md 4 章): 3D の物を道の口 rm_engine.path.space に差し出す。
//   枠    その物のワールド行列 (親の Transform も含む。描くときと同じ game_x_3d::WorldMatrixOf) の原点と 3 本の軸
//   置く  ワールドの位置と前 (+Z) の向き・上から、親から見た Transform の値を作って書く (大きさはそのまま)
//         円は道の物の X-Z の面 (flat = false)

#include "rm_engine/path_x_3d/runtime/Register.h"

#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/paths/runtime/PathSpace.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"

#include <cmath>

namespace rm::path_x_3d {

namespace {

using game_production::Scene;

space3d::Transform* TransformOf(Scene& scene, int entity) {
    game_production::SceneEntity* e = scene.Find(entity);
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<space3d::Transform>().name) : nullptr;
    return c && c->Known() ? static_cast<space3d::Transform*>(c->value.Get()) : nullptr;
}

bool Frame(Scene& scene, int entity, path::PathFrame& out) {
    if (!TransformOf(scene, entity)) return false;  // 3D の物ではない
    const space3d::Mat4 m = game_x_3d::WorldMatrixOf(scene, entity, true);
    out.origin = {m.m[3][0], m.m[3][1], m.m[3][2]};
    out.x = {m.m[0][0], m.m[0][1], m.m[0][2]};
    out.y = {m.m[1][0], m.m[1][1], m.m[1][2]};
    out.z = {m.m[2][0], m.m[2][1], m.m[2][2]};
    return true;
}

// 前 (+Z) を `face` に、上をなるべく `up` にする回転 (左手系: rm::Transform3D::LookAt と同じ作り方)。
space3d::Mat4 FacingRotation(const Vec3& face, const Vec3& up) {
    const Vec3 z = space3d::Normalize(face);
    Vec3 x = space3d::Normalize(space3d::Cross(up, z));
    if (space3d::Length(x) == 0) x = space3d::Normalize(space3d::Cross(std::fabs(z.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, z));
    const Vec3 y = space3d::Cross(z, x);
    space3d::Mat4 r;
    const Vec3 cols[3] = {x, y, z};
    for (int c = 0; c < 3; ++c) {
        r.m[c][0] = cols[c].x;
        r.m[c][1] = cols[c].y;
        r.m[c][2] = cols[c].z;
    }
    return r;
}

bool Place(Scene& scene, int entity, const Vec3& position, const Vec3* face, const Vec3& up, const Vec3& offsetDeg) {
    space3d::Transform* t = TransformOf(scene, entity);
    if (!t) return false;
    const space3d::Mat4 world = game_x_3d::WorldMatrixOf(scene, entity, true);
    const space3d::Mat4 parent = game_x_3d::WorldMatrixOf(scene, entity, false);
    space3d::WorldPlacement want = space3d::Decompose(world, t->rotation);
    want.position = position;
    if (face && space3d::Length(*face) > 0) {
        // 前を向ける回転の後に、その物の軸で向きのずれ (モデルの正面が +Z でないとき)。
        const space3d::Mat4 r = FacingRotation(*face, up) * space3d::RotationMatrix(offsetDeg);
        want.rotation = space3d::EulerFromRotation(r, want.rotation);
    }
    *t = space3d::FromWorld(*t, parent, want);
    return true;
}

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    static const path::PathSpaceInfo kSpace{"3d", false, &Frame, &Place};
    registry.Contribute(path::kPathSpacePoint, kSpace);
}

}  // namespace rm::path_x_3d

RM_RUNTIME_ENTRY(rm_engine, path_x_3d, rm::path_x_3d::RegisterRuntime)
