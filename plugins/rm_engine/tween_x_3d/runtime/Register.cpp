// つなぎ Tween × 3D (docs/TWEEN.md 2): 3D の物のつまみを Tween の口 rm_engine.tween.target に差し出す。
//   位置・回転 (度)・大きさ   その物の Transform (親から見た値)
//   色 (透明度も)             その物の メッシュ (3D モデル) の「色」(描く色に掛ける。透明度 < 1 は不透明の材質も透ける:
//                             space3d の MeshDraw::color のアルファ。0 は描かない - game_x_3d の MeshShown)

#include "rm_engine/tween_x_3d/runtime/Register.h"

#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/tween/runtime/TweenTarget.h"

namespace rm::tween_x_3d {

namespace {

using game_production::Scene;
using tween::TweenChannel;
using tween::TweenValue;

template <class T>
T* PartOf(Scene& scene, int entity) {
    game_production::SceneEntity* e = scene.Find(entity);
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}

Vec3* VectorOf(space3d::Transform& t, TweenChannel channel) {
    switch (channel) {
        case TweenChannel::Position: return &t.position;
        case TweenChannel::Rotation: return &t.rotation;
        case TweenChannel::Scale: return &t.scale;
        case TweenChannel::Color: return nullptr;
    }
    return nullptr;
}

bool Read(Scene& scene, int entity, TweenChannel channel, TweenValue& out) {
    space3d::Transform* t = PartOf<space3d::Transform>(scene, entity);
    if (!t) return false;  // 3D の物ではない
    if (channel == TweenChannel::Color) {
        const game_x_3d::MeshRenderer* m = PartOf<game_x_3d::MeshRenderer>(scene, entity);
        if (!m) return false;
        out = {{m->color.r, m->color.g, m->color.b, m->color.a}};
        return true;
    }
    const Vec3* v = VectorOf(*t, channel);
    out = {{v->x, v->y, v->z, 0}};
    return true;
}

bool Write(Scene& scene, int entity, TweenChannel channel, const TweenValue& value) {
    if (channel == TweenChannel::Color) {
        game_x_3d::MeshRenderer* m = PartOf<game_x_3d::MeshRenderer>(scene, entity);
        if (!m) return false;
        auto unit = [](float f) { return f < 0 ? 0.f : f > 1 ? 1.f : f; };  // (行き過ぎて戻る の曲線でも 0..1 の色)
        m->color = {unit(value.v[0]), unit(value.v[1]), unit(value.v[2]), unit(value.v[3])};
        return true;
    }
    space3d::Transform* t = PartOf<space3d::Transform>(scene, entity);
    if (!t) return false;
    *VectorOf(*t, channel) = {value.v[0], value.v[1], value.v[2]};
    return true;
}

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    static const tween::TweenTargetInfo kTarget{"3d", &Read, &Write};
    registry.Contribute(tween::kTweenTargetPoint, kTarget);
}

}  // namespace rm::tween_x_3d

RM_RUNTIME_ENTRY(rm_engine, tween_x_3d, rm::tween_x_3d::RegisterRuntime)
