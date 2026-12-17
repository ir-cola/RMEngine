// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 3D アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "A3Boss.h"

#include "A3Game.h"
#include "RM3D.h"
#include "RMAction3D.h"
#include "RMPhysics.h"

#include <format>

namespace rm::action3d {

void A3Boss::BeginPlay(rm::Entity self) {
    awake = false;
    maxHp = hp;
    phase = 1;
    state = 0;
    timer = 0;
    sinceCharge = 0;
    flash = 0;
    baseColor = rm::Object::GetColor(Body(self));
    yaw = rm::Transform3D(self).Rotation().y;
    if (ring.id != 0) {
        ringScale = rm::Transform3D(rm::Entity(ring)).Scale();
        rm::Entity(ring).SetActive(false);
    }
}

void A3Boss::Tick(rm::Entity self, float dt) {
    const rm::Transform3D t(self);
    const rm::Vec3 at = t.WorldPosition();
    const rm::Entity player = rm::FindWithTag("Player");
    const bool alive = player.Valid() && player.Active();
    const rm::Vec3 target = alive ? rm::Transform3D(player).WorldPosition() : at;
    const float dist = FlatDistance(at, target);
    A3Game* game = A3Game::Find();
    if (!awake) {
        rm::Character::Move(self, {0, 0, 0});
        if (alive && dist <= wake) {
            awake = true;
            rm::Log::Info(std::format("3D アクション: ボス「{}」との戦いが始まりました (体力 {})", title, hp));
            if (game) game->BossAwake(self);
        }
        return;
    }
    if (flash > 0) flash -= dt;
    timer -= dt;
    sinceCharge += dt;
    rm::Vec3 move{0, 0, 0};
    const rm::Entity r = ring.id != 0 ? rm::Entity(ring) : rm::Entity();
    switch (state) {
        case 0:  // 歩いて近づく。近ければたたきつけ、離れて時間がたっていれば突進。
            if (!alive) break;
            if (dist <= slamReach) {
                state = 1;
                timer = Windup();
                if (r.Valid()) r.SetActive(true);
            } else if (sinceCharge > 4.0f / Speedup() && dist > slamReach * 1.8f) {
                state = 2;
                timer = Windup();
            } else {
                move = Chase(at, target, speed * Speedup(), slamReach * 0.6f);
            }
            yaw = TurnToward(yaw, YawTo(at, target, yaw), 240.0f * Speedup() * dt);
            break;
        case 1: {  // たたきつけをためる: 輪が広がる。
            const float k = 1.0f - (timer > 0 ? timer / Windup() : 0.0f);
            if (r.Valid()) {
                rm::Transform3D(r).SetScale(rm::Vec3{ringScale.x * k, ringScale.y, ringScale.z * k});
            }
            if (timer <= 0) {
                if (r.Valid()) r.SetActive(false);
                if (alive && dist <= slamRadius && std::fabs(target.y - at.y) < 1.5f && game) game->HurtPlayer(slamDamage, at);
                rm::Log::Info("3D アクション: ボスがたたきつけました");
                state = 4;
                timer = rest;
            }
            break;
        }
        case 2:  // 突進をためる: 向きを決める。
            yaw = TurnToward(yaw, YawTo(at, target, yaw), 360.0f * dt);
            if (timer <= 0) {
                const rm::Vec3 d = FlatDirection(at, target);
                dash = rm::Vec3{d.x, 0, d.z} * (chargeSpeed * Speedup());
                if (d.x == 0 && d.z == 0) dash = t.Forward() * (chargeSpeed * Speedup());
                state = 3;
                timer = chargeTime;
                chargeHit = false;
                sinceCharge = 0;
            }
            break;
        case 3:  // 突進。
            move = dash;
            if (!chargeHit && alive && dist <= 1.8f && std::fabs(target.y - at.y) < 1.5f && game) {
                chargeHit = true;
                game->HurtPlayer(chargeDamage, at);
            }
            if (timer <= 0) {
                state = 4;
                timer = rest;
            }
            break;
        default:
            if (timer <= 0) state = 0;
            break;
    }
    rm::Character::Move(self, move);
    t.SetRotation(rm::Vec3{0, yaw, 0});
    const rm::Entity b = Body(self);
    if (flash > 0) rm::Object::SetColor(b, rm::Color{1, 1, 1, 1});
    else if (state == 1 || state == 2) rm::Object::SetColor(b, windupColor);
    else rm::Object::SetColor(b, phase >= 2 ? angryColor : baseColor);
}

bool A3Boss::Hurt(rm::Entity self, int amount, rm::Vec3 from) {
    (void)from;
    if (!awake) {
        awake = true;
        if (A3Game* g = A3Game::Find()) g->BossAwake(self);
    }
    flash = 0.15f;
    const bool down = action3d::Hurt(hp, amount);
    const int p = BossPhase(hp, maxHp, 2);
    if (p > phase && !down) {
        phase = p;
        rm::Log::Info(std::format("3D アクション: ボス「{}」が怒りました (体力 {})", title, hp));
    }
    if (!down) return false;
    const rm::Vec3 at = rm::Transform3D(self).WorldPosition();
    rm::Log::Info(std::format("3D アクション: ボス「{}」を倒しました", title));
    if (!defeated.Empty()) {
        if (const rm::Entity fx = rm::Spawn(defeated); fx.Valid()) rm::Transform3D(fx).SetWorldPosition(at + rm::Vec3{0, 1.5f, 0});
    }
    if (ring.id != 0) rm::Entity(ring).SetActive(false);
    self.Destroy();
    return true;
}

}  // namespace rm::action3d
