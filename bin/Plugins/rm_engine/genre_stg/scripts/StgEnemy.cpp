// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "StgEnemy.h"

#include "StgBullet.h"
#include "StgCommon.h"

namespace rm::stg {

void StgEnemy::BeginPlay(rm::Entity self) {
    self.SetTag("StgEnemy");
    time = 0;
    fireTimer = firstDelay;
    ringOffset = 0;
    startX = rm::Transform2D(self).WorldPosition().x;
    maxHp = hp;
    flash = 0;
    stage = 0;
    stageTime = 0;
    dead = false;
    canFire = move != StgMove::StopAndGo;
    const rm::Entity look = body.id != 0 ? rm::Entity(body) : self;
    baseColor = rm::Object::GetColor(look);
}

bool StgEnemy::Damage(rm::Entity self, int amount) {
    if (dead || shield) return false;
    hp -= amount;
    if (flash <= 0) rm::Object::SetColor(body.id != 0 ? rm::Entity(body) : self, {1, 1, 1, baseColor.a});
    flash = 0.05f;
    if (hp <= 0) dead = true;
    return dead;
}

void StgEnemy::Tick(rm::Entity self, float dt) {
    time += dt;
    if (flash > 0) {
        flash -= dt;
        if (flash <= 0) rm::Object::SetColor(body.id != 0 ? rm::Entity(body) : self, baseColor);
    }

    // 動く。
    rm::Transform2D t(self);
    rm::Vec2 p = t.WorldPosition();
    switch (move) {
        case StgMove::Straight: p = p + velocity * dt; break;
        case StgMove::Wave:
            p.y += velocity.y * dt;
            startX += velocity.x * dt;
            p.x = Sway(startX, waveWidth, waveSpeed, time);
            break;
        case StgMove::StopAndGo:
            stageTime += dt;
            if (stage == 0) {
                p.y -= enterSpeed * dt;
                if (p.y <= stopY) {
                    p.y = stopY;
                    stage = 1;
                    stageTime = 0;
                    canFire = true;
                    fireTimer = firstDelay;
                }
            } else if (stage == 1) {
                if (stageTime >= stopTime) {
                    stage = 2;
                    canFire = false;
                }
            } else {
                p = p + velocity * dt;
            }
            break;
        case StgMove::None: break;
    }
    t.SetWorldPosition(p);

    // 撃つ (画面に入ってから)。
    rm::Vec2 min{-100, -100}, max{100, 100};
    CameraBox(min, max);
    const bool onScreen = !Outside(p, min, max, -0.2f);
    if (fire != StgFire::None && canFire && onScreen && !bullet.Empty()) {
        fireTimer -= dt;
        if (fireTimer <= 0) {
            fireTimer += fireInterval;
            const rm::Entity player = rm::FindWithTag("Player");
            const float aim = player.Valid() ? AimDegrees(p, rm::Transform2D(player).WorldPosition()) : -90.0f;
            std::vector<float> angles;
            if (fire == StgFire::Aimed) angles = {aim};
            if (fire == StgFire::Fan) angles = FanAngles(aim, bulletCount, spread);
            if (fire == StgFire::Ring) {
                angles = RingAngles(bulletCount, ringOffset);
                ringOffset += ringTurn;
            }
            for (float a : angles) {
                const rm::Entity b = SpawnAt(bullet, p);
                if (auto* s = b.GetScript<StgBullet>()) s->velocity = FromDegrees(a, bulletSpeed);
            }
        }
    }

    // 画面の下 (や横) へ去ったら消える (得点なし)。出てすぐ (上の外) は消さない。
    if (time > 1.0f && (p.y < min.y - 1.5f || p.x < min.x - 2.0f || p.x > max.x + 2.0f || p.y > max.y + 3.0f)) self.Destroy();
}

}  // namespace rm::stg
