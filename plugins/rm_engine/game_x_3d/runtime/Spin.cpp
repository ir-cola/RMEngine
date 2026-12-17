#include "rm_engine/game_x_3d/runtime/Spin.h"

#include "rm_engine/game_production/runtime/LocalTime.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <cmath>

namespace rm::game_x_3d {

namespace {

// -360 から 360 の間に収める (同じ回転。インスペクターの数字が際限なく大きくならない)。
float Wrap(float degrees) { return std::fmod(degrees, 360.f); }

}  // namespace

void RunSpin(game_production::SystemContext& ctx) {
    const std::string transform = reflect::TypeOf<space3d::Transform>().name;
    const game_production::LocalTimeReader local(ctx.scene);  // (ヒットストップ: 物ごとの速さ)
    game_production::ForEachComponent(ctx.scene, reflect::TypeOf<Spin>().name, [&](game_production::SceneEntity& e, game_production::Component& c) {
        game_production::Component* t = e.FindComponent(transform);
        if (!t || !t->Known()) return;
        const auto& spin = *static_cast<const Spin*>(c.value.Get());
        auto& r = static_cast<space3d::Transform*>(t->value.Get())->rotation;
        const float dt = ctx.dt * local(e.data.id);
        r.x = Wrap(r.x + spin.degreesPerSecond.x * dt);
        r.y = Wrap(r.y + spin.degreesPerSecond.y * dt);
        r.z = Wrap(r.z + spin.degreesPerSecond.z * dt);
    });
}

}  // namespace rm::game_x_3d
