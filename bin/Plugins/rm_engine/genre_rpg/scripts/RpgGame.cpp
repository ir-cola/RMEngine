// RM-TEMPLATE-BEGIN
// テンプレートのスクリプト (プラグイン ジャンル: RPG)。このファイルは書き換えないでください: プラグインを入れ直すと
// 元に戻ります。改造するときは、インスペクターの部品の ⋮ → 「自分のスクリプトにする…」で Assets/Scripts に写します。
// RM-TEMPLATE-END
#include "RpgGame.h"

#include "RM2D.h"
#include "RMPhysics.h"
#include "RMUI.h"
#include "RpgNpc.h"
#include "RpgPlayer.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace rm::rpg {

namespace {

// 会話の後にすること。
enum Then { kNone = 0, kCommand = 1, kEnemyTurn = 2, kEndBattle = 3, kLost = 4 };
// 選んでいるもの。
enum Asking { kAskInn = 1, kAskShop = 2, kAskSave = 3, kAskMenu = 4, kAskCommand = 5 };

void Show(const rm::EntityRef& e, bool on) {
    if (e.id != 0) rm::Entity(e).SetActive(on);
}
void Text(const rm::EntityRef& e, const std::string& text) {
    if (e.id != 0) rm::UI::SetText(rm::Entity(e), text);
}

}  // namespace

Stats RpgGame::GetStats() const { return {level, exp, maxHp, hp, attack, defense}; }
void RpgGame::SetStats(const Stats& s) {
    level = s.level;
    exp = s.exp;
    maxHp = s.maxHp;
    hp = s.hp;
    attack = s.attack;
    defense = s.defense;
}

void RpgGame::BeginPlay(rm::Entity self) {
    self.SetTag("RpgGame");
    mode = 0;
    pages.clear();
    options.clear();
    inBattle = false;
    walkedSince = 0;
    lastWalked = 0;
    shownStatus.clear();
    Show(window, false);
    Show(choiceWindow, false);
    Show(battleScreen, false);
    ShowStatus();
    rm::Log::Info(std::format("RPG: 始めました ({} レベル {}・体力 {}/{}・{} G・薬 {})", heroName, level, hp, maxHp, gold, potions));
}

void RpgGame::ShowStatus() {
    const std::string s = std::format("{}  Lv {}\nHP {} / {}\n{} G   薬 {}", heroName, level, hp, maxHp, gold, potions);
    if (s == shownStatus) return;
    shownStatus = s;
    Text(statusText, s);
}

void RpgGame::Say(std::vector<std::string> text, int next) {
    pages = std::move(text);
    then = next;
    mode = 1;
    Show(choiceWindow, false);
    ShowPage();
}

void RpgGame::ShowPage() {
    Show(window, true);
    Text(windowText, pages.empty() ? std::string() : pages.front());
}

void RpgGame::Ask(const std::string& question, std::vector<std::string> choices, int what) {
    options = std::move(choices);
    asking = what;
    cursor = 0;
    mode = 2;
    if (!question.empty()) {
        Show(window, true);
        Text(windowText, question);
    }
    Show(choiceWindow, true);
    ShowChoice();
}

void RpgGame::ShowChoice() {
    std::string s;
    for (size_t i = 0; i < options.size(); ++i) s += (static_cast<int>(i) == cursor ? "▶ " : "　 ") + options[i] + "\n";
    Text(choiceText, s);
}

void RpgGame::Close() {
    mode = 0;
    pages.clear();
    Show(window, false);
    Show(choiceWindow, false);
}

void RpgGame::Talk(rm::Entity npc) {
    const RpgNpc* n = npc.GetScript<RpgNpc>();
    if (!n) return;
    std::vector<std::string> lines;
    for (const std::string& l : n->lines) lines.push_back(std::format("{}「{}」", npc.Name(), l));
    if (lines.empty()) lines.push_back(std::format("{}「……」", npc.Name()));
    rm::Log::Info(std::format("RPG: 「{}」と話しました", npc.Name()));
    npcPrice = n->price;
    switch (n->role) {
        case RpgRole::Talk: Say(lines, kNone); return;
        case RpgRole::Inn: Ask(lines.front() + std::format("\n(1 泊 {} G。持っているお金 {} G)", npcPrice, gold), {"泊まる", "やめる"}, kAskInn); return;
        case RpgRole::Shop: Ask(lines.front() + std::format("\n(薬 1 つ {} G。持っている数 {})", npcPrice, potions), {"買う", "やめる"}, kAskShop); return;
        case RpgRole::Save: Ask(lines.front(), {"セーブする", "やめる"}, kAskSave); return;
    }
}

void RpgGame::Picked(int option) {
    const int what = asking;
    Show(choiceWindow, false);
    if (what == kAskInn) {
        if (option != 0) return Say({"またどうぞ。"}, kNone);
        if (!Buy(gold, npcPrice)) return Say({"お金が足りないようです。"}, kNone);
        hp = maxHp;
        rm::Log::Info(std::format("RPG: 宿屋に泊まりました (体力 {}・残り {} G)", hp, gold));
        return Say({"ゆっくり休んだ。体力が全部回復した！"}, kNone);
    }
    if (what == kAskShop) {
        if (option != 0) return Say({"またどうぞ。"}, kNone);
        if (!Buy(gold, npcPrice)) return Say({"お金が足りないようです。"}, kNone);
        ++potions;
        rm::Log::Info(std::format("RPG: 薬を買いました (薬 {}・残り {} G)", potions, gold));
        return Say({std::format("薬を 1 つ買った。(持っている数 {})", potions)}, kNone);
    }
    if (what == kAskSave || (what == kAskMenu && option == 1)) {
        if (what == kAskSave && option != 0) return Close();
        const bool ok = rm::Save::WriteWorld(saveSlot);
        rm::Log::Info(ok ? std::format("RPG: セーブしました (スロット {})", saveSlot) : std::string("RPG: セーブできませんでした"));
        return Say({ok ? "冒険の記録を残した。" : "セーブできなかった…"}, kNone);
    }
    if (what == kAskMenu) {
        if (option == 0) {
            const Stats s = GetStats();
            return Say({std::format("{}  レベル {}\n体力 {} / {}   攻撃 {}   防御 {}\n経験値 {} (次のレベルまで {})\nお金 {} G   薬 {}", heroName,
                                    s.level, s.hp, s.maxHp, s.attack, s.defense, s.exp, std::max(0, ExpForLevel(s.level) - s.exp), gold,
                                    potions)},
                       kNone);
        }
        if (option == 2) {
            if (!rm::Save::HasWorld(saveSlot)) return Say({"セーブがありません。"}, kNone);
            rm::Log::Info(std::format("RPG: ロードします (スロット {})", saveSlot));
            Close();
            rm::Save::ReadWorld(saveSlot);
            return;
        }
        return Close();
    }
    if (what == kAskCommand) Command(option);
}

void RpgGame::StartBattle() {
    if (enemies.empty()) return;
    foe = enemies[static_cast<size_t>(rm::Random::Range(0, static_cast<int>(enemies.size()) - 1))];
    foeHp = foe.hp;
    inBattle = true;
    walkedSince = 0;
    Show(battleScreen, true);
    Text(enemyNameText, std::format("{}  Lv {}", foe.name, foe.level));
    if (enemyHpBar.id != 0) rm::UI::SetBar(rm::Entity(enemyHpBar), 1);
    if (enemyImage.id != 0) rm::UI::SetImageColor(rm::Entity(enemyImage), foe.color);
    rm::Log::Info(std::format("RPG: 「{}」が現れました", foe.name));
    Say({std::format("{} が現れた！", foe.name)}, kCommand);
}

void RpgGame::EndBattle() {
    inBattle = false;
    Show(battleScreen, false);
    Close();
}

void RpgGame::Command(int option) {
    Stats me = GetStats();
    if (option == 0) {  // たたかう
        const int dmg = Damage(me.attack, foe.defense, rm::Random::Value());
        foeHp = std::max(0, foeHp - dmg);
        if (enemyHpBar.id != 0) rm::UI::SetBar(rm::Entity(enemyHpBar), static_cast<float>(foeHp) / static_cast<float>(std::max(foe.hp, 1)));
        std::vector<std::string> text{std::format("{} の攻撃！ {} に {} のダメージ！", heroName, foe.name, dmg)};
        if (foeHp > 0) return Say(text, kEnemyTurn);
        // 勝った: 経験値とお金。レベルは続けて上がることもある。
        me.exp += foe.exp;
        gold += foe.gold;
        text.push_back(std::format("{} をやっつけた！\n経験値 {} と {} G を手に入れた。", foe.name, foe.exp, foe.gold));
        rm::Log::Info(std::format("RPG: 「{}」に勝ちました (経験値 {}・{} G)", foe.name, foe.exp, foe.gold));
        while (LevelUp(me)) {
            text.push_back(std::format("レベルが {} に上がった！\n体力 {}  攻撃 {}  防御 {}", me.level, me.maxHp, me.attack, me.defense));
            rm::Log::Info(std::format("RPG: レベルが {} に上がりました", me.level));
        }
        SetStats(me);
        return Say(text, kEndBattle);
    }
    if (option == 1) {  // くすり
        if (potions <= 0) return Say({"薬を持っていない！"}, kCommand);
        --potions;
        const int healed = Heal(me, potionHeal);
        SetStats(me);
        rm::Log::Info(std::format("RPG: 薬を使いました (体力 {}・残り {})", me.hp, potions));
        return Say({std::format("薬を使った。体力が {} 回復した！", healed)}, kEnemyTurn);
    }
    // にげる
    if (Escape(me.level, foe.level, rm::Random::Value())) {
        rm::Log::Info("RPG: 逃げました");
        return Say({"うまく逃げきれた！"}, kEndBattle);
    }
    Say({"逃げられなかった！"}, kEnemyTurn);
}

void RpgGame::Next(int what) {
    if (what == kCommand) return Ask("", {"たたかう", "くすり", "にげる"}, kAskCommand);
    if (what == kEnemyTurn) {
        const int dmg = Damage(foe.attack, defense, rm::Random::Value());
        hp = std::max(0, hp - dmg);
        if (hp > 0) return Say({std::format("{} の攻撃！ {} のダメージを受けた。", foe.name, dmg)}, kCommand);
        rm::Log::Info(std::format("RPG: 「{}」に負けました", foe.name));
        return Say({std::format("{} の攻撃！ {} のダメージを受けた。", foe.name, dmg), std::format("{} は力尽きた…", heroName)}, kLost);
    }
    if (what == kLost) {
        // 負けた: お金が半分になり、宿屋の前で目を覚ます。
        gold /= 2;
        hp = maxHp;
        const rm::Entity me(player);
        rm::Transform2D(me).SetWorldPosition(homePoint);
        if (auto* p = me.GetScript<RpgPlayer>()) p->last = homePoint;
        inBattle = false;
        Show(battleScreen, false);
        rm::Log::Info(std::format("RPG: 町に戻りました (お金 {} G)", gold));
        return Say({"…気がつくと、町に戻っていた。(お金が半分になった)"}, kNone);
    }
    if (what == kEndBattle) return EndBattle();
    Close();
}

void RpgGame::Tick(rm::Entity self, float dt) {
    (void)self;
    (void)dt;
    const rm::Entity me(player);
    RpgPlayer* walker = me.GetScript<RpgPlayer>();
    const bool submit = !submitAction.empty() && rm::Input::Pressed(submitAction.c_str());
    const bool cancel = !cancelAction.empty() && rm::Input::Pressed(cancelAction.c_str());

    if (mode == 1) {  // 会話: 決定で次のページ
        if (submit) {
            if (!pages.empty()) pages.erase(pages.begin());
            if (!pages.empty()) {
                ShowPage();
            } else {
                Show(window, false);
                mode = 0;
                Next(then);
            }
        }
    } else if (mode == 2) {  // 選択: 上下で選び、決定で選ぶ。取り消しは最後の選択肢 (戦いのコマンドでは何もしない)。
        const bool up = !upAction.empty() && rm::Input::Pressed(upAction.c_str());
        const bool down = !downAction.empty() && rm::Input::Pressed(downAction.c_str());
        if (up || down) {
            cursor = MoveCursor(cursor, up ? -1 : 1, static_cast<int>(options.size()));
            ShowChoice();
        }
        if (submit) {
            mode = 0;
            Picked(cursor);
        } else if (cancel && asking != kAskCommand) {
            mode = 0;
            Picked(static_cast<int>(options.size()) - 1);
        }
    } else {  // 歩く
        if (walker) {
            const float step = walker->walked - lastWalked;
            lastWalked = walker->walked;
            walkedSince += step;
            const rm::Vec2 p = rm::Transform2D(me).WorldPosition();
            bool grass = false;
            for (const RpgArea& a : encounterAreas) grass = grass || (p.x >= a.min.x && p.x <= a.max.x && p.y >= a.min.y && p.y <= a.max.y);
            if (grass && Encounter(walkedSince, step, safeDistance, encounterRate, rm::Random::Value())) StartBattle();
        }
        if (mode == 0 && submit) {
            // 近くの町の人 (向いている方を優先して、一番近い人)。
            const rm::Vec2 p = rm::Transform2D(me).WorldPosition();
            rm::Entity best;
            float bestD = 1e9f;
            for (const rm::Entity& n : rm::FindAllWithTag("RpgNpc")) {
                const RpgNpc* npc = n.GetScript<RpgNpc>();
                if (!npc) continue;
                const rm::Vec2 q = rm::Transform2D(n).WorldPosition();
                const float d = std::sqrt((q.x - p.x) * (q.x - p.x) + (q.y - p.y) * (q.y - p.y));
                if (d <= npc->radius && d < bestD) {
                    best = n;
                    bestD = d;
                }
            }
            if (best.Valid()) Talk(best);
        } else if (mode == 0 && cancel) {
            Ask("", {"つよさ", "セーブ", "ロード", "とじる"}, kAskMenu);
        }
    }
    if (walker) walker->frozen = mode != 0 || inBattle;
    ShowStatus();
}

}  // namespace rm::rpg
