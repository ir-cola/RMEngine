// RMRpg.h - 見下ろしの RPG の計算 (プラグイン ジャンル: RPG が提供する)。経験値とレベル・ダメージ・逃げる・敵に出会う・
// お金で買う・宿・コマンドの選び。
//
// テンプレートのスクリプト (RPG のゲーム・戦い) がこれを使う: 同じ式は 1 か所。自分のスクリプトからも使える (RM.h の後に):
//
//   #include "RM.h"
//   #include "RMRpg.h"
//   int dmg = rm::rpg::Damage(attack, defense, rm::Random::Range(0.0f, 1.0f));
//   while (rm::rpg::LevelUp(stats)) rm::Log::Info("レベルが上がった");
//
// 乱数はスクリプトが rm::Random で作って 0..1 の値を渡す (リプレイで同じ動きになる)。どの関数も純粋 (エンジンを呼ばない)。
#pragma once

#include <algorithm>
#include <cmath>

namespace rm::rpg {

// 主人公の強さ。
struct Stats {
    int level = 1;
    int exp = 0;      // 今までに得た経験値の合計
    int maxHp = 30;
    int hp = 30;
    int attack = 8;
    int defense = 3;
};

// レベル level から次へ上がるのに要る経験値の合計 (1 → 2: 10・2 → 3: 30・3 → 4: 60 …)。
inline int ExpForLevel(int level) {
    level = std::max(level, 1);
    return 5 * level * (level + 1);
}

// 経験値が足りていれば 1 つレベルを上げ、強さを増やす (体力は全部回復)。true: 上がった (続けて上がることもあるので繰り返す)。
inline bool LevelUp(Stats& s) {
    if (s.exp < ExpForLevel(s.level)) return false;
    ++s.level;
    s.maxHp += 8;
    s.attack += 3;
    s.defense += 2;
    s.hp = s.maxHp;
    return true;
}

// ダメージ: 攻撃 - 防御の半分を基に、roll (0..1) で ±20% ゆらす。最低 1。
inline int Damage(int attack, int defense, float roll) {
    const float base = std::max(1.0f, static_cast<float>(attack) - static_cast<float>(defense) * 0.5f);
    const float k = 0.8f + 0.4f * std::clamp(roll, 0.0f, 1.0f);
    return std::max(1, static_cast<int>(std::lround(base * k)));
}

// 逃げられるか (roll 0..1)。自分のレベルが敵より高いほど逃げやすい (50% から 1 レベルごとに 10%。10%〜95%)。
inline bool Escape(int myLevel, int enemyLevel, float roll) {
    const float chance = std::clamp(0.5f + 0.1f * static_cast<float>(myLevel - enemyLevel), 0.1f, 0.95f);
    return roll < chance;
}

// 草むらを歩いた距離 walked (m) で敵に出会うか: 安全な距離 safe を歩くまでは出会わず、その後は 1 m ごとに rate の割合。
// roll は今のフレームの乱数 (0..1)、step はこのフレームに歩いた距離。
inline bool Encounter(float walked, float step, float safe, float rate, float roll) {
    if (walked < safe || step <= 0) return false;
    return roll < std::clamp(rate * step, 0.0f, 1.0f);
}

// お金 gold で、値段 price の物を count 個買う。true: 買えた (gold を減らす)。
inline bool Buy(int& gold, int price, int count = 1) {
    const long long cost = static_cast<long long>(std::max(price, 0)) * std::max(count, 0);
    if (cost > gold) return false;
    gold -= static_cast<int>(cost);
    return true;
}

// 薬で回復: hp を amount だけ (最大まで)。戻り値: 回復した量。
inline int Heal(Stats& s, int amount) {
    const int before = s.hp;
    s.hp = std::min(s.maxHp, s.hp + std::max(amount, 0));
    return s.hp - before;
}

// メニューの選び: 今の番号 cursor を delta (上 -1 / 下 +1) だけ動かす (端で反対の端へ回る)。
inline int MoveCursor(int cursor, int delta, int count) {
    if (count <= 0) return 0;
    return ((cursor + delta) % count + count) % count;
}

}  // namespace rm::rpg
