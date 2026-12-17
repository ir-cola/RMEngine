#pragma once
// 遊ぶ人の設定から、効かせる値を決める純粋な計算 (docs/ACCESSIBILITY.md 2-b)。tests/TestAccessibility.cpp でテストする。
//
//   ゲームの設定 (既定の値・見せる項目) + 遊ぶ人の値 (options.json の組 "accessibility")
//     ─ EffectiveOptions ─▶ 見せない項目はゲームの既定・範囲に収めた値 ─ Fraction ─▶ 倍率 (0..1)

#include "rm_engine/game_production/runtime/Accessibility.h"

#include <string>

namespace rm::game_production {
struct ScriptWorld;
struct GameSettings;
}  // namespace rm::game_production

namespace rm::accessibility {

using game_production::AccessibilityOptions;
using game_production::AccessibilitySettings;
using game_production::ColorVision;

// 遊ぶ人の組の名前 (options.json の groups のキー・rm::Options の第 1 引数)。
inline constexpr char kGroupName[] = "accessibility";

// 効かせる値: 見せない項目は `game.defaults`、見せる項目は `player` (null: まだ無い → 既定)。割合は 0..100 に収める。
AccessibilityOptions EffectiveOptions(const AccessibilitySettings& game, const AccessibilityOptions* player);
// 割合 (0..100 %) を倍率 (0..1) に。数でない: 1。
float Fraction(float percent);
// 今のゲームの効かせる値 (`world` の遊ぶ人の設定 + ゲームの設定)。
AccessibilityOptions CurrentOptions(const game_production::ScriptWorld* world, const game_production::GameSettings* settings);
// ログの 1 行 ("揺れ 50%・動きを減らす・音量 100 / 80 / 100%・文字 ×1.5・字幕 あり")。
std::string Describe(const AccessibilityOptions& o);

}  // namespace rm::accessibility
