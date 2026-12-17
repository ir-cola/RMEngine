// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン デカール × 物理)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "DecalShooter.h"

#include "RM3D.h"
#include "RMDecals.h"
#include "RMPhysics.h"

#include <string>

namespace rm::decals_x_physics {

namespace {

// `from` から `dir` へ撃って、当たった面に貼る。貼った: true。
bool Shoot(const DecalShooter& s, rm::Entity self, rm::Vec3 from, rm::Vec3 dir) {
    rm::Physics::RayHit hit;
    if (!rm::Physics::RaycastIgnoring(from, dir, s.distance, self, &hit)) return false;
    const float scale = 1.0f + rm::Random::Range(-s.sizeJitter, s.sizeJitter);
    return rm::Decals(rm::Entity(s.look)).Stamp(hit.point, hit.normal, rm::Random::Range(0.0f, 360.0f), scale);
}

}  // namespace

void DecalShooter::Tick(rm::Entity self, float) {
    const rm::Transform3D me(self);
    // 初めに撃つ: 物理の物ができてから (当たらなければ次のフレームにもう一度。10 フレームまで)。
    if (!started && startTries < 10) {
        ++startTries;
        int hits = 0;
        const float k = rm::Math::Tan(spread * rm::Math::Deg2Rad);
        for (int i = 0; i < startShots; ++i) {
            const rm::Vec2 r = rm::Random::InsideUnitCircle() * k;
            const rm::Vec3 dir = rm::Normalize(me.Forward() + me.Right() * r.x + me.Up() * r.y);
            if (Shoot(*this, self, me.WorldPosition(), dir)) ++hits;
        }
        if (hits > 0 || startShots == 0) {
            started = true;
            if (hits > 0) rm::Log::Info("弾の跡を撃つ: 初めに " + std::to_string(hits) + " 個貼りました");
        }
    }
    if (!rm::Input::Pressed(action.c_str())) return;
    rm::Vec3 from = me.WorldPosition(), dir = me.Forward();
    rm::Vec3 o, d;
    if (rm::Mouse::OverGame() && rm::Camera::Main().ScreenRay(rm::Mouse::Position(), o, d)) from = o, dir = d;
    Shoot(*this, self, from, dir);
}

}  // namespace rm::decals_x_physics
