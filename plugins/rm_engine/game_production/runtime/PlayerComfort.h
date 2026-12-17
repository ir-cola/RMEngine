#pragma once
// 遊ぶ人に合わせて弱める値の置き場 (docs/ACCESSIBILITY.md 2-a)。書くのはプラグイン「アクセシビリティ」(遊ぶ人の設定から)、
// 読むのは効かせる所 (3D の仕上げ・ゲーム UI の動き …)。プラグインが入っていないゲームは既定のまま (今までと同じ)。
// 揺れの倍率は CameraShake.h (SetShakeScale)。
//
// ゲーム 1 つ (エディターの Play 1 つ) の間の値: アクセシビリティのサービスが毎フレーム書き、終わりに ResetComfort で戻す。

#include <string>
#include <string_view>
#include <vector>

namespace rm::game_production {

// 動きを減らす: 3D の動きのブレと被写界深度を切り、UI の出る・消える動きを kReducedMotionSpeed 倍の速さで終える。
void SetReduceMotion(bool on);
bool ReduceMotion();
inline constexpr float kReducedMotionSpeed = 4.f;
// UI の出る・消える動きの時間の進み方 (1: そのまま。動きを減らす: kReducedMotionSpeed)。
float MotionSpeed();
inline float MotionSpeedFor(bool reduce) { return reduce ? kReducedMotionSpeed : 1.f; }

// 押しっぱなし ↔ 切り替え: 遊ぶ人が切り替えにしたアクションの名前 (コンマで区切る。ゲームの「切り替えにできる」アクションだけ効く)。
void SetToggleActions(std::string_view list);
const std::vector<std::string>& ToggleActions();

// 全部を既定に (揺れ 1・動きを減らさない・切り替えなし)。
void ResetComfort();

}  // namespace rm::game_production
