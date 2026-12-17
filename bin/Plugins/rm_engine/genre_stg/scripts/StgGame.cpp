// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: STG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "StgGame.h"

#include "RMUI.h"
#include "StgBoss.h"
#include "StgBullet.h"
#include "StgCommon.h"
#include "StgEnemy.h"
#include "StgItem.h"
#include "StgPlayer.h"

#include <algorithm>
#include <cstdio>
#include <format>

namespace rm::stg {

namespace {
std::string Repeat(const char* mark, int n) {
    std::string s;
    for (int i = 0; i < n; ++i) s += mark;
    return s;
}
void ClearEnemyBullets() {
    for (const rm::Entity& b : rm::FindAllWithTag("StgBullet")) b.Destroy();
}
}  // namespace

void StgGame::BeginPlay(rm::Entity self) {
    self.SetTag("StgGame");
    time = 0;
    state = 0;
    endTime = 0;
    score = 0;
    lifeLeft = lives;
    bombLeft = bombs;
    spawned.assign(waves.size(), 0);
    bossOut = false;
    bossEntity = {};
    shownText.clear();
    if (bossBar.id != 0) rm::Entity(bossBar).SetActive(false);
    if (messageText.id != 0) {
        rm::Entity(messageText).SetActive(true);
        rm::UI::SetText(rm::Entity(messageText), "STAGE 1");
    }
    ShowStatus();
    rm::Log::Info(std::format("STG: 面を始めました (波 {} 個・ボスは {} 秒)", waves.size(), bossTime));
}

void StgGame::AddScore(long long points) {
    score += points;
}

void StgGame::ShowStatus() {
    const StgPlayer* p = player.id != 0 ? rm::Entity(player).GetScript<StgPlayer>() : nullptr;
    const int power = p ? p->power : 1;
    const int maxPower = p ? p->maxPower : 4;
    char digits[32];
    std::snprintf(digits, sizeof(digits), "%09lld", score);
    const std::string text = std::string(digits) + "|" + std::to_string(lifeLeft) + "|" + std::to_string(bombLeft) + "|" + std::to_string(power);
    if (text == shownText) return;
    shownText = text;
    if (scoreText.id != 0) rm::UI::SetText(rm::Entity(scoreText), std::string("得点  ") + digits);
    if (livesText.id != 0) rm::UI::SetText(rm::Entity(livesText), "残機  " + Repeat("★", lifeLeft));
    if (bombsText.id != 0) rm::UI::SetText(rm::Entity(bombsText), "ボム  " + Repeat("●", bombLeft));
    if (powerText.id != 0) rm::UI::SetText(rm::Entity(powerText), power >= maxPower ? std::string("パワー  MAX") : std::format("パワー  {} / {}", power, maxPower));
}

void StgGame::Kill(rm::Entity enemy, bool byBomb) {
    StgEnemy* e = enemy.GetScript<StgEnemy>();
    if (!e) return;
    e->dead = true;
    const rm::Vec2 at = rm::Transform2D(enemy).WorldPosition();
    AddScore(e->score);
    const bool isBoss = enemy.GetScript<StgBoss>() != nullptr;
    const rm::PrefabRef& boom = !e->explosion.Empty() ? e->explosion : (isBoss && !bigExplosion.Empty() ? bigExplosion : explosion);
    SpawnAt(boom, at);
    if (!e->dropItem.Empty() && rm::Random::Chance(e->dropChance)) SpawnAt(e->dropItem, at);
    enemy.Destroy();
    if (isBoss) {
        rm::Log::Info(std::format("STG: ボス「{}」を倒しました{}", enemy.Name(), byBomb ? " (ボム)" : ""));
        End(true);
    }
}

void StgGame::HitPlayer() {
    const rm::Entity pl(player);
    StgPlayer* p = pl.GetScript<StgPlayer>();
    if (!p) return;
    SpawnAt(explosion, rm::Transform2D(pl).WorldPosition());
    ClearEnemyBullets();
    if (lifeLeft <= 0) {
        rm::Log::Info("STG: 自機がやられました (残機なし)");
        pl.SetActive(false);
        End(false);
        return;
    }
    --lifeLeft;
    p->power = std::max(1, p->power - 1);
    p->invincible = hitInvincible;
    rm::Transform2D(pl).SetWorldPosition({(p->areaMin.x + p->areaMax.x) * 0.5f, p->areaMin.y + 0.6f});
    rm::Log::Info(std::format("STG: 自機がやられました (残機 {})", lifeLeft));
}

void StgGame::UseBomb() {
    const rm::Entity pl(player);
    StgPlayer* p = pl.GetScript<StgPlayer>();
    if (!p || bombLeft <= 0) return;
    --bombLeft;
    p->invincible = std::max(p->invincible, bombInvincible);
    SpawnAt(bombFlash, rm::Transform2D(pl).WorldPosition());
    ClearEnemyBullets();
    rm::Vec2 min{-100, -100}, max{100, 100};
    CameraBox(min, max);
    int hit = 0;
    for (const rm::Entity& enemy : rm::FindAllWithTag("StgEnemy")) {
        StgEnemy* e = enemy.GetScript<StgEnemy>();
        if (!e || e->dead || Outside(rm::Transform2D(enemy).WorldPosition(), min, max, 0)) continue;
        ++hit;
        if (e->Damage(enemy, bombDamage)) Kill(enemy, true);
    }
    rm::Log::Info(std::format("STG: ボムを使いました (残り {}・敵 {} 体に当てました)", bombLeft, hit));
}

void StgGame::End(bool clear) {
    if (state != 0) return;
    state = clear ? 1 : 2;
    endTime = 0;
    ClearEnemyBullets();
    if (bossBar.id != 0) rm::Entity(bossBar).SetActive(false);
    if (messageText.id != 0) {
        rm::Entity(messageText).SetActive(true);
        rm::UI::SetText(rm::Entity(messageText), clear ? std::format("STAGE CLEAR!\n得点 {}\nZ でもう一度", score) : std::string("GAME OVER\nZ でやり直し"));
    }
    rm::Log::Info(clear ? std::format("STG: 面をクリアしました (得点 {})", score) : std::format("STG: ゲームオーバー (得点 {})", score));
}

void StgGame::Tick(rm::Entity self, float dt) {
    (void)self;
    time += dt;

    // 面の初めの知らせを消す。
    if (state == 0 && time > 2.5f && time - dt <= 2.5f && messageText.id != 0) rm::Entity(messageText).SetActive(false);

    // 終わった後: 少し待ってから、やり直しのアクションで面の初めから。
    if (state != 0) {
        endTime += dt;
        if (endTime > 1.0f && !restartAction.empty() && rm::Input::Pressed(restartAction.c_str())) {
            rm::Log::Info("STG: やり直します");
            rm::Game::LoadScene(rm::Game::SceneIndex());
        }
        ShowStatus();
        return;
    }

    // 波: 時刻の来た分だけ出す。
    if (spawned.size() != waves.size()) spawned.resize(waves.size(), 0);
    for (size_t i = 0; i < waves.size(); ++i) {
        const StgWave& w = waves[i];
        const int due = DueCount(time, w.time, w.interval, w.count);
        for (int k = spawned[i]; k < due; ++k) SpawnAt(w.enemy, w.start + w.step * static_cast<float>(k));
        if (spawned[i] == 0 && due > 0) rm::Log::Info(std::format("STG: 波 {} を出しました (敵 {} 体)", i + 1, w.count));
        spawned[i] = due;
    }

    // ボス。
    if (!bossOut && time >= bossTime) {
        bossOut = true;
        if (!boss.Empty()) {
            const rm::Entity b = SpawnAt(boss, bossStart);
            bossEntity = rm::EntityRef{b.id};
            if (auto* s = b.GetScript<StgBoss>()) s->hpBar = bossBar;
            if (bossBar.id != 0) rm::Entity(bossBar).SetActive(true);
        } else {
            End(true);
        }
    }

    // 当たり。
    const rm::Entity pl(player);
    StgPlayer* p = pl.Valid() && pl.Active() ? pl.GetScript<StgPlayer>() : nullptr;
    const std::vector<rm::Entity> enemies = rm::FindAllWithTag("StgEnemy");
    for (const rm::Entity& shot : rm::FindAllWithTag("StgShot")) {
        const StgBullet* b = shot.GetScript<StgBullet>();
        if (!b) continue;
        const rm::Vec2 sp = rm::Transform2D(shot).WorldPosition();
        for (const rm::Entity& enemy : enemies) {
            StgEnemy* e = enemy.GetScript<StgEnemy>();
            if (!e || e->dead || !CircleHit(sp, b->radius, rm::Transform2D(enemy).WorldPosition(), e->radius)) continue;
            if (e->Damage(enemy, b->damage)) Kill(enemy, false);
            shot.Destroy();
            break;
        }
        if (state != 0) return;
    }
    if (p) {
        const rm::Vec2 pp = rm::Transform2D(pl).WorldPosition();
        bool hit = false;
        if (p->invincible <= 0) {
            for (const rm::Entity& b : rm::FindAllWithTag("StgBullet")) {
                const StgBullet* s = b.GetScript<StgBullet>();
                if (s && CircleHit(pp, p->hitRadius, rm::Transform2D(b).WorldPosition(), s->radius)) { hit = true; break; }
            }
            for (const rm::Entity& enemy : enemies) {
                const StgEnemy* e = enemy.GetScript<StgEnemy>();
                if (!hit && e && !e->dead && CircleHit(pp, p->hitRadius, rm::Transform2D(enemy).WorldPosition(), e->radius * 0.7f)) hit = true;
            }
        }
        if (hit) HitPlayer();
        for (const rm::Entity& it : rm::FindAllWithTag("StgItem")) {
            const StgItem* item = it.GetScript<StgItem>();
            if (!item || !CircleHit(pp, p->pickupRadius, rm::Transform2D(it).WorldPosition(), item->radius)) continue;
            switch (item->kind) {
                case StgItemKind::Power:
                    if (p->power < p->maxPower) ++p->power;
                    else AddScore(item->score);
                    break;
                case StgItemKind::Score: AddScore(item->score); break;
                case StgItemKind::Bomb: bombLeft = std::min(maxBombs, bombLeft + 1); break;
                case StgItemKind::Life: ++lifeLeft; break;
            }
            it.Destroy();
        }
        if (state == 0 && !bombAction.empty() && rm::Input::Pressed(bombAction.c_str())) UseBomb();
    }
    ShowStatus();
}

}  // namespace rm::stg
