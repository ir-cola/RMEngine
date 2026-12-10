#pragma once
// 音 - 揺らす効果 (docs/AUDIO_MIXER.md 10 章。段階 ④ 色づけ): コーラス・フランジャー・フェイザー・トレモロ。
// どれもゆっくりした波 (LFO。DspCommon.h の LfoValue) で何かを揺らす。速さは Hz (1 秒に揺れる回数)。
// 左右の広がり (spread) は、右 (奇数のチャンネル) の波の位相をずらす (100% で半周)。
//
//   chorus    少し遅らせた音 (声の数だけ、波の位相をずらして) の遅れを揺らし、元の音に重ねる (厚く広がる)
//   flanger   とても短い遅れ (0.1〜15 ms) を揺らし、くり返しで入り口へ戻す (くし形の溝が動く「シュワー」)
//   phaser    1 次の全域通過フィルターを段の数だけ重ね、元の音と混ぜて溝を作る。溝の周波数を揺らす
//   tremolo   音の大きさを揺らす (左右をずらすとオートパン)

#include "rm_engine/audio/runtime/Effect.h"

#include <memory>
#include <span>

namespace rm::audio::dsp {

std::span<const EffectParam> ChorusParams();   // rate depth delay voices spread mix
std::span<const EffectParam> FlangerParams();  // rate depth delay feedback spread mix
std::span<const EffectParam> PhaserParams();   // rate stages center depth feedback spread mix
std::span<const EffectParam> TremoloParams();  // rate depth shape spread

std::unique_ptr<Effect> CreateChorus();
std::unique_ptr<Effect> CreateFlanger();
std::unique_ptr<Effect> CreatePhaser();
std::unique_ptr<Effect> CreateTremolo();

// フェイザーの段の数 (選ぶ欄の番号 → 段の数)。
inline constexpr int kPhaserStages[] = {2, 4, 6, 8, 12};

}  // namespace rm::audio::dsp
