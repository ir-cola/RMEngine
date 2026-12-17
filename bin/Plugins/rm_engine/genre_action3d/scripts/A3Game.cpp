// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 3D アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "A3Game.h"

#include "A3Boss.h"
#include "A3Enemy.h"
#include "RM3D.h"
#include "RMAction3D.h"
#include "RMPhysics.h"
#include "RMUI.h"

#include <format>

namespace rm::action3d {

namespace {
// 残っている雑魚 (3D アクションの敵) の数。
int CountEnemies() {
    int n = 0;
    for (const rm::Entity& e : rm::FindAllWithTag("A3Enemy")) {
        if (e.GetScript<A3Enemy>()) ++n;
    }
    return n;
}
}  // namespace

void A3Game::BeginPlay(rm::Entity) {
    hp = maxHp;
    state = 0;
    time = 0;
    endTime = 0;
    invincible = 0;
    swing = 0;
    cooldown = 0;
    gateOpen = false;
    boss = rm::Entity();
    score = 0;
    if (player.id != 0) safe = rm::Transform3D(rm::Entity(player)).WorldPosition();
    if (bossBar.id != 0) {
        const rm::Entity bar(bossBar);
        const rm::Entity up = bar.Parent();
        (up.Valid() ? up : bar).SetActive(false);
    }
    enemiesLeft = CountEnemies();
    rm::Log::Info(std::format("3D アクション: 始めました (体力 {}・雑魚 {} 体)", hp, enemiesLeft));
    Say(enemiesLeft > 0 ? "敵を倒して門を開けろ！" : "ボスを倒せ！", 2.5f);
    UpdateTexts();
}

void A3Game::Say(const std::string& text, float seconds) {
    if (messageText.id != 0) rm::UI::SetText(rm::Entity(messageText), text);
    messageLeft = seconds;
}

void A3Game::HurtPlayer(int damage, rm::Vec3 from) {
    if (state != 0 || invincible > 0 || damage <= 0 || player.id == 0) return;
    const rm::Entity me(player);
    const bool down = Hurt(hp, damage);
    invincible = hitInvincible;
    rm::Character::Launch(me, 4.0f);
    (void)from;
    if (!down) {
        rm::Log::Info(std::format("3D アクション: やられました (体力 {})", hp));
    } else {
        state = 2;
        endTime = 0;
        me.SetActive(false);
        rm::Log::Info(std::format("3D アクション: ゲームオーバー (得点 {})", score));
        Say("GAME OVER", 1e9f);
    }
    UpdateTexts();
}

bool A3Game::HealPlayer(int amount) {
    if (state != 0 || hp >= maxHp) return false;
    Heal(hp, maxHp, amount);
    rm::Log::Info(std::format("3D アクション: 回復しました (体力 {})", hp));
    UpdateTexts();
    return true;
}

void A3Game::BossAwake(rm::Entity b) {
    if (boss.Valid()) return;
    boss = b;
    if (bossBar.id != 0) {
        const rm::Entity bar(bossBar);
        const rm::Entity up = bar.Parent();
        (up.Valid() ? up : bar).SetActive(true);
    }
}

void A3Game::Attack() {
    const rm::Entity me(player);
    const rm::Transform3D t(me);
    const rm::Vec3 at = t.WorldPosition();
    const rm::Vec3 forward = t.Forward();
    int hits = 0;
    for (const rm::Entity& e : rm::FindAllWithTag("A3Enemy")) {
        const rm::Vec3 p = rm::Transform3D(e).WorldPosition();
        if (!InFront(at, forward, p, attackRange, attackDot, 2.5f)) continue;
        ++hits;
        if (!slash.Empty()) {
            if (const rm::Entity fx = rm::Spawn(slash); fx.Valid()) rm::Transform3D(fx).SetWorldPosition((at + p) * 0.5f + rm::Vec3{0, 1.0f, 0});
        }
        if (A3Enemy* en = e.GetScript<A3Enemy>()) {
            const int points = en->score;
            if (en->Hurt(e, attackDamage, at)) score += points;
        } else if (A3Boss* b = e.GetScript<A3Boss>()) {
            const int points = b->score;
            if (b->Hurt(e, attackDamage, at)) {
                score += points;
                state = 1;
                endTime = 0;
                rm::Log::Info(std::format("3D アクション: クリアしました (得点 {}・体力 {})", score, hp));
                Say("CLEAR!", 1e9f);
            }
        }
    }
    (void)hits;
}

void A3Game::Tick(rm::Entity, float dt) {
    time += dt;
    if (messageLeft > 0) {
        messageLeft -= dt;
        if (messageLeft <= 0 && messageText.id != 0) rm::UI::SetText(rm::Entity(messageText), "");
    }
    if (state != 0) {
        endTime += dt;
        if (endTime > 1.0f && rm::Input::Pressed(restartAction.c_str())) {
            rm::Log::Info("3D アクション: やり直します");
            rm::Game::LoadScene(rm::Game::SceneIndex());
        }
        if (body.id != 0) rm::Entity(body).SetActive(true);
        UpdateTexts();
        return;
    }
    if (player.id == 0) return;
    const rm::Entity me(player);
    const rm::Transform3D t(me);
    // 無敵の点滅。
    if (invincible > 0) invincible -= dt;
    if (body.id != 0) rm::Entity(body).SetActive(BlinkVisible(invincible));
    // 攻撃と剣。
    if (cooldown > 0) cooldown -= dt;
    if (cooldown <= 0 && rm::Input::Pressed(attackAction.c_str())) {
        cooldown = attackCooldown;
        swing = swingTime;
        Attack();
    }
    if (swing > 0) swing -= dt;
    if (sword.id != 0) {
        const float k = swing > 0 ? 1.0f - swing / swingTime : 1.0f;
        const float yawDeg = swing > 0 ? -80.0f + 160.0f * k : 20.0f;
        rm::Transform3D(rm::Entity(sword)).SetRotation(rm::Vec3{swing > 0 ? 70.0f : 20.0f, yawDeg, 0});
    }
    // 立っていた所を覚え、落ちたらそこへ戻す。
    const rm::Vec3 at = t.WorldPosition();
    groundedFor = rm::Character::Grounded(me) ? groundedFor + dt : 0.0f;
    if (groundedFor > 0.3f) safe = at;
    if (at.y < killY && state == 0) {
        rm::Log::Info("3D アクション: 落ちました");
        t.SetWorldPosition(safe + rm::Vec3{0, 0.5f, 0});
        groundedFor = 0;
        const float keep = invincible;
        invincible = 0;
        HurtPlayer(1, safe);
        if (invincible <= 0) invincible = keep;
        if (state != 0) return;
    }
    // 門: 雑魚を全部倒すと開く。
    enemiesLeft = CountEnemies();
    if (!gateOpen && enemiesLeft == 0) {
        gateOpen = true;
        if (gate.id != 0) {
            rm::Entity(gate).SetActive(false);
            rm::Log::Info("3D アクション: 門が開きました");
            Say("門が開いた！", 2.5f);
        }
    }
    UpdateTexts();
}

void A3Game::UpdateTexts() {
    if (hpBar.id != 0) rm::UI::SetBar(rm::Entity(hpBar), maxHp > 0 ? static_cast<float>(hp) / static_cast<float>(maxHp) : 0.0f);
    if (hpText.id != 0) rm::UI::SetText(rm::Entity(hpText), std::format("HP {}/{}", hp, maxHp));
    if (enemiesText.id != 0) {
        rm::UI::SetText(rm::Entity(enemiesText), enemiesLeft > 0 ? std::format("のこりの敵  {}", enemiesLeft) : std::string("ボスへ！"));
    }
    if (scoreText.id != 0) rm::UI::SetText(rm::Entity(scoreText), std::format("得点  {}", score));
    if (bossBar.id != 0 && boss.Valid()) {
        if (const A3Boss* b = boss.GetScript<A3Boss>()) {
            rm::UI::SetBar(rm::Entity(bossBar), b->maxHp > 0 ? static_cast<float>(b->hp) / static_cast<float>(b->maxHp) : 0.0f);
        }
    }
}

}  // namespace rm::action3d
