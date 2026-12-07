// つなぎ Tween × 2D (docs/TWEEN.md 2): 2D の物のつまみを Tween の口 rm_engine.tween.target に差し出す。
// 値は 3D と同じ float 4 つで受け渡し、2D で使わない成分は捨てる (rm::Tween は 3D と 2D で同じ呼び方: 7 章):
//   位置     Transform 2D の位置 = (x, y)。z は捨てる (読むときは 0)
//   回転     Transform 2D の回転 (度。反時計回りが +) = z。x と y は捨てる (読むときは 0)
//   大きさ   Transform 2D の大きさ = (x, y)。z は捨てる (読むときは 1)
//   色       スプライトの「色」(透明度も)

#include "rm_engine/tween_x_2d/runtime/Register.h"

#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/tween/runtime/TweenTarget.h"

namespace rm::tween_x_2d {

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

bool Read(Scene& scene, int entity, TweenChannel channel, TweenValue& out) {
    space2d::Transform2D* t = PartOf<space2d::Transform2D>(scene, entity);
    if (!t) return false;  // 2D の物ではない
    switch (channel) {
        case TweenChannel::Position: out = {{t->position.x, t->position.y, 0, 0}}; return true;
        case TweenChannel::Rotation: out = {{0, 0, t->rotation, 0}}; return true;
        case TweenChannel::Scale: out = {{t->scale.x, t->scale.y, 1, 0}}; return true;
        case TweenChannel::Color: {
            const game_x_2d::Sprite* s = PartOf<game_x_2d::Sprite>(scene, entity);
            if (!s) return false;
            out = {{s->color.r, s->color.g, s->color.b, s->color.a}};
            return true;
        }
    }
    return false;
}

bool Write(Scene& scene, int entity, TweenChannel channel, const TweenValue& value) {
    if (channel == TweenChannel::Color) {
        game_x_2d::Sprite* s = PartOf<game_x_2d::Sprite>(scene, entity);
        if (!s) return false;
        auto unit = [](float f) { return f < 0 ? 0.f : f > 1 ? 1.f : f; };  // (行き過ぎて戻る の曲線でも 0..1 の色)
        s->color = {unit(value.v[0]), unit(value.v[1]), unit(value.v[2]), unit(value.v[3])};
        return true;
    }
    space2d::Transform2D* t = PartOf<space2d::Transform2D>(scene, entity);
    if (!t) return false;
    switch (channel) {
        case TweenChannel::Position: t->position = {value.v[0], value.v[1]}; break;
        case TweenChannel::Rotation: t->rotation = value.v[2]; break;
        case TweenChannel::Scale: t->scale = {value.v[0], value.v[1]}; break;
        case TweenChannel::Color: break;
    }
    return true;
}

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    static const tween::TweenTargetInfo kTarget{"2d", &Read, &Write};
    registry.Contribute(tween::kTweenTargetPoint, kTarget);
}

}  // namespace rm::tween_x_2d

RM_RUNTIME_ENTRY(rm_engine, tween_x_2d, rm::tween_x_2d::RegisterRuntime)
