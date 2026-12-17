// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 3D アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "A3Enemy.h"

#include "A3Game.h"
#include "RM3D.h"
#include "RMAction3D.h"
#include "RMMath.h"
#include "RMPhysics.h"

#include <format>

namespace rm::action3d {

void A3Enemy::BeginPlay(rm::Entity self) {
    state = 0;
    timer = 0;
    stun = 0;
    flash = 0;
    startHp = hp;
    baseColor = rm::Object::GetColor(Body(self));
    yaw = rm::Transform3D(self).Rotation().y;
}

void A3Enemy::Tick(rm::Entity self, float dt) {
    const rm::Entity me = self;
    const rm::Transform3D t(me);
    const rm::Vec3 at = t.WorldPosition();
    const rm::Entity player = rm::FindWithTag("Player");
    const bool seen = player.Valid() && player.Active() && FlatDistance(at, rm::Transform3D(player).WorldPosition()) <= sight;
    const rm::Vec3 target = player.Valid() ? rm::Transform3D(player).WorldPosition() : at;

    if (flash > 0) flash -= dt;
    timer -= dt;
    rm::Vec3 move{0, 0, 0};
    if (stun > 0) {
        stun -= dt;
        move = knock;
    } else {
        switch (state) {
            case 0:
                if (seen) state = 1;
                break;
            case 1:
                if (!seen) {
                    state = 0;
                } else if (FlatDistance(at, target) <= reach && timer <= 0) {
                    state = 2;
                    timer = windup;
                } else {
                    move = Chase(at, target, speed, reach * 0.8f);
                }
                break;
            case 2:
                if (timer <= 0) {
                    // 前の扇に遊ぶ人がいれば当たる。
                    if (player.Valid() && InFront(at, t.Forward(), target, reach + 0.4f, 0.2f)) {
                        if (A3Game* g = A3Game::Find()) g->HurtPlayer(damage, at);
                    }
                    state = 3;
                    timer = cooldown;
                }
                break;
            default:
                if (timer <= 0) state = seen ? 1 : 0;
                break;
        }
        if (state == 1 || state == 2) yaw = TurnToward(yaw, YawTo(at, target, yaw), 540.0f * dt);
    }
    rm::Character::Move(me, move);
    t.SetRotation(rm::Vec3{0, yaw, 0});
    // 色: 攻撃を受けた白 > ためる色 > 元の色。
    const rm::Entity b = Body(me);
    if (flash > 0) rm::Object::SetColor(b, rm::Color{1, 1, 1, 1});
    else if (state == 2 && stun <= 0) rm::Object::SetColor(b, windupColor);
    else rm::Object::SetColor(b, baseColor);
}

bool A3Enemy::Hurt(rm::Entity self, int amount, rm::Vec3 from) {
    const rm::Vec3 at = rm::Transform3D(self).WorldPosition();
    flash = 0.15f;
    stun = 0.35f;
    const rm::Vec3 k = Knockback(from, at, 6.0f, 0);
    knock = k;
    rm::Character::Launch(self, 3.0f);
    if (state == 2) {  // ためている途中で受けると攻撃は取り消し
        state = 3;
        timer = cooldown * 0.5f;
    }
    if (!action3d::Hurt(hp, amount)) return false;
    rm::Log::Info(std::format("3D アクション: 「{}」を倒しました", self.Name()));
    if (!defeated.Empty()) {
        if (const rm::Entity fx = rm::Spawn(defeated); fx.Valid()) rm::Transform3D(fx).SetWorldPosition(at + rm::Vec3{0, 0.8f, 0});
    }
    if (!drop.Empty() && rm::Random::Chance(dropChance)) {
        if (const rm::Entity d = rm::Spawn(drop); d.Valid()) rm::Transform3D(d).SetWorldPosition(at + rm::Vec3{0, 0.6f, 0});
    }
    self.Destroy();
    return true;
}

}  // namespace rm::action3d
