// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "StgBoss.h"

#include "RMUI.h"
#include "StgBullet.h"
#include "StgCommon.h"
#include "StgEnemy.h"

#include <format>

namespace rm::stg {

namespace {
void BossShoot(const rm::PrefabRef& prefab, rm::Vec2 from, const std::vector<float>& angles, float speed) {
    for (float a : angles) {
        const rm::Entity b = SpawnAt(prefab, from);
        if (auto* s = b.GetScript<StgBullet>()) s->velocity = FromDegrees(a, speed);
    }
}
}  // namespace

void StgBoss::BeginPlay(rm::Entity self) {
    time = 0;
    entered = false;
    phase = -1;
    timerA = timerB = 0;
    spin = 0;
    if (auto* e = self.GetScript<StgEnemy>()) e->shield = true;  // 入ってくる間は効かない
    if (hpBar.id != 0) rm::UI::SetBar(rm::Entity(hpBar), 1);
    rm::Log::Info(std::format("STG のボス: 「{}」が出ました", self.Name()));
}

void StgBoss::Tick(rm::Entity self, float dt) {
    StgEnemy* enemy = self.GetScript<StgEnemy>();
    rm::Transform2D t(self);
    rm::Vec2 p = t.WorldPosition();
    if (!entered) {
        const rm::Vec2 to = home - p;
        const float d = rm::Length(to);
        if (d <= enterSpeed * dt) {
            p = home;
            entered = true;
            if (enemy) enemy->shield = false;
        } else {
            p = p + to * (enterSpeed * dt / d);
        }
        t.SetWorldPosition(p);
        return;
    }
    time += dt;
    p.x = Sway(home.x, swayWidth, swaySpeed, time);
    t.SetWorldPosition(p);
    if (!enemy) return;
    if (hpBar.id != 0) rm::UI::SetBar(rm::Entity(hpBar), enemy->maxHp > 0 ? static_cast<float>(enemy->hp) / static_cast<float>(enemy->maxHp) : 0.0f);

    const int now = BossPhase(static_cast<float>(enemy->hp), static_cast<float>(enemy->maxHp), 3);
    if (now != phase) {
        phase = now;
        timerA = 1.0f;
        timerB = 2.0f;
        rm::Log::Info(std::format("STG のボス: {} 段目", phase + 1));
    }
    const rm::PrefabRef& big = bigBullet.Empty() ? bullet : bigBullet;
    const rm::Entity player = rm::FindWithTag("Player");
    const float aim = player.Valid() ? AimDegrees(p, rm::Transform2D(player).WorldPosition()) : -90.0f;
    timerA -= dt;
    timerB -= dt;
    if (phase == 0) {  // 狙う扇と、ゆっくりの大きな輪
        if (timerA <= 0) { timerA += 0.9f; BossShoot(bullet, p, FanAngles(aim, 5, 40), bulletSpeed * 1.2f); }
        if (timerB <= 0) { timerB += 2.2f; spin += 10; BossShoot(big, p, RingAngles(18, spin), bulletSpeed * 0.7f); }
    } else if (phase == 1) {  // 3 本の腕の渦
        if (timerA <= 0) { timerA += 0.1f; spin += 11; BossShoot(bullet, p, RingAngles(3, spin), bulletSpeed); }
        if (timerB <= 0) { timerB += 1.6f; BossShoot(big, p, {aim}, bulletSpeed * 1.4f); }
    } else {  // 互い違いの輪と、速い扇
        if (timerA <= 0) { timerA += 0.6f; spin += 7.5f; BossShoot(bullet, p, RingAngles(24, spin), bulletSpeed * 0.9f); }
        if (timerB <= 0) { timerB += 1.2f; BossShoot(big, p, FanAngles(aim, 7, 70), bulletSpeed * 1.5f); }
    }
}

}  // namespace rm::stg
