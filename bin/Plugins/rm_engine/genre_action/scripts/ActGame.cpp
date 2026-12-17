// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: 横アクション)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "ActGame.h"

#include "ActCheckpoint.h"
#include "ActEnemy.h"
#include "ActGoal.h"
#include "ActPickup.h"
#include "RM2D.h"
#include "RMAction.h"
#include "RMPhysics.h"
#include "RMUI.h"

#include <cmath>
#include <format>

namespace rm::action {

namespace {

rm::Entity SpawnAt(const rm::PrefabRef& prefab, rm::Vec2 at) {
    const rm::Entity e = rm::Spawn(prefab);
    if (e.Valid()) rm::Transform2D(e).SetWorldPosition(at);
    return e;
}

}  // namespace

void ActGame::BeginPlay(rm::Entity self) {
    self.SetTag("ActGame");
    state = 0;
    time = 0;
    wait = 0;
    score = 0;
    coins = 0;
    lifeLeft = lives;
    invincible = 0;
    hasCheckpoint = false;
    shown = true;
    shownText.clear();
    const rm::Entity me(player);
    respawn = rm::Transform2D(me).WorldPosition();
    respawnName = "スタート";
    prevFeet = respawn.y;
    Message("START!");
    ShowStatus();
    rm::Log::Info(std::format("横アクション: 面を始めました (残機 {}・敵 {} 体・コイン {} 枚)", lifeLeft,
                              rm::FindAllWithTag("ActEnemy").size(), rm::FindAllWithTag("ActPickup").size()));
}

void ActGame::Message(const std::string& text) {
    if (messageText.id == 0 || text == shownText) return;
    shownText = text;
    rm::UI::SetText(rm::Entity(messageText), text);
}

void ActGame::ShowStatus() {
    if (scoreText.id != 0) rm::UI::SetText(rm::Entity(scoreText), std::format("得点  {:06}", ClampScore(score)));
    if (coinsText.id != 0) rm::UI::SetText(rm::Entity(coinsText), std::format("コイン  × {}", coins));
    if (livesText.id != 0) rm::UI::SetText(rm::Entity(livesText), std::format("残機  × {}", lifeLeft));
}

void ActGame::Die(const char* why) {
    const rm::Entity me(player);
    SpawnAt(down, rm::Transform2D(me).WorldPosition() + rm::Vec2{0, 0.5f});
    me.SetActive(false);
    if (!LoseLife(lifeLeft)) {
        rm::Log::Info(std::format("横アクション: やられました ({}・残機なし)", why));
        Finish(false);
        return;
    }
    rm::Log::Info(std::format("横アクション: やられました ({}・残機 {})", why, lifeLeft));
    state = 1;
    wait = 0;
    ShowStatus();
}

void ActGame::Respawn() {
    const rm::Entity me(player);
    rm::Transform2D(me).SetWorldPosition(respawn);
    me.SetActive(true);
    rm::Character::SetVerticalSpeed(me, 0);
    prevFeet = respawn.y;
    invincible = hitInvincible;
    state = 0;
    wait = 0;
    rm::Log::Info(std::format("横アクション: 「{}」から出直します (残機 {})", respawnName, lifeLeft));
}

void ActGame::Finish(bool clear) {
    state = clear ? 2 : 3;
    wait = 0;
    Message(clear ? std::format("COURSE CLEAR!\n得点 {}  コイン {} 枚\nEnter でもう一度", score, coins)
                  : std::string("GAME OVER\nEnter でやり直し"));
    rm::Log::Info(clear ? std::format("横アクション: ゴールしました (得点 {}・コイン {} 枚)", score, coins)
                        : std::format("横アクション: ゲームオーバー (得点 {})", score));
    ShowStatus();
}

void ActGame::Tick(rm::Entity self, float dt) {
    (void)self;
    time += dt;
    wait += dt;
    if (state == 0 && time > 1.5f && shownText == "START!") Message("");

    if (state == 2 || state == 3) {
        if (wait > 0.5f && !restartAction.empty() && rm::Input::Pressed(restartAction.c_str())) {
            rm::Log::Info("横アクション: やり直します");
            rm::Game::LoadScene(rm::Game::SceneIndex());
        }
        return;
    }
    if (state == 1) {
        if (wait >= respawnDelay) Respawn();
        return;
    }

    const rm::Entity me(player);
    if (!me.Valid()) return;
    const rm::Vec2 feet = rm::Transform2D(me).WorldPosition();
    rm::Vec2 size = rm::Character::Size(me);  // x = 半径、y = 高さ
    if (size.x <= 0) size = {0.35f, 1.0f};
    const rm::Vec2 half{size.x, size.y * 0.5f};
    const rm::Vec2 center = feet + rm::Vec2{0, half.y};
    const float vy = dt > 0 ? (feet.y - prevFeet) / dt : 0;
    prevFeet = feet.y;

    // 無敵の間は点滅。
    bool show = true;
    if (invincible > 0) {
        invincible -= dt;
        show = invincible <= 0 || std::fmod(invincible, 0.2f) > 0.1f;
    }
    if (body.id != 0 && show != shown) {
        rm::Entity(body).SetActive(show);
        shown = show;
    }

    // 穴に落ちた。
    if (Fell(feet.y, killY)) {
        Die("穴に落ちた");
        return;
    }

    // 敵: 上から踏むと倒す (トゲは踏めない)。横や下から当たるとやられる。
    for (const rm::Entity& e : rm::FindAllWithTag("ActEnemy")) {
        ActEnemy* enemy = e.GetScript<ActEnemy>();
        if (!enemy) continue;
        const rm::Vec2 c = enemy->Center(e);
        if (!BoxHit(center, half, c, enemy->half)) continue;
        if (enemy->stompable && Stomped(feet.y, vy, c.y)) {
            score += enemy->score;
            SpawnAt(defeated, rm::Transform2D(e).WorldPosition());
            rm::Log::Info(std::format("横アクション: 「{}」を踏みました", e.Name()));
            e.Destroy();
            rm::Character::Launch(me, stompBounce);
            ShowStatus();
            continue;
        }
        if (invincible <= 0) {
            Die(enemy->stompable ? "敵に当たった" : "トゲに当たった");
            return;
        }
    }

    // 拾う物。
    for (const rm::Entity& e : rm::FindAllWithTag("ActPickup")) {
        const ActPickup* item = e.GetScript<ActPickup>();
        if (!item) continue;
        const rm::Vec2 p = rm::Transform2D(e).WorldPosition();
        if (!BoxHit(center, half, p, {item->radius, item->radius})) continue;
        score += item->score;
        if (item->kind == ActPickupKind::Life) {
            ++lifeLeft;
            rm::Log::Info(std::format("横アクション: 1UP (残機 {})", lifeLeft));
        } else {
            ++coins;
            if (coinsForLife > 0 && coins % coinsForLife == 0) {
                ++lifeLeft;
                rm::Log::Info(std::format("横アクション: コイン {} 枚で 1UP (残機 {})", coins, lifeLeft));
            }
        }
        SpawnAt(sparkle, p);
        e.Destroy();
        ShowStatus();
    }

    // 中間地点 (一番右のものから出直す)。
    for (const rm::Entity& e : rm::FindAllWithTag("ActCheckpoint")) {
        ActCheckpoint* cp = e.GetScript<ActCheckpoint>();
        if (!cp || cp->reached) continue;
        const rm::Vec2 p = rm::Transform2D(e).WorldPosition();
        if (!BoxHit(center, half, p + rm::Vec2{0, cp->half.y}, cp->half)) continue;
        cp->Reach(e);
        if (BetterCheckpoint(respawn.x, hasCheckpoint, p.x)) {
            respawn = p + cp->spawnOffset;
            respawnName = e.Name();
            hasCheckpoint = true;
        }
        rm::Log::Info(std::format("横アクション: 中間地点「{}」に着きました", e.Name()));
    }

    // ゴール。
    for (const rm::Entity& e : rm::FindAllWithTag("ActGoal")) {
        const ActGoal* goal = e.GetScript<ActGoal>();
        if (!goal) continue;
        if (BoxHit(center, half, rm::Transform2D(e).WorldPosition() + goal->offset, goal->half)) {
            Finish(true);
            return;
        }
    }
}

}  // namespace rm::action
