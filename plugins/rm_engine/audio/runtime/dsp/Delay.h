#pragma once
// 音 - ディレイ (delay。docs/AUDIO_MIXER.md 3 章)。チャンネルごとの遅延線 (最大 2 秒)。遅れた音の一部を
// 入り口へ戻して、やまびこをくり返す。戻りの中に 1 次のローパス (くり返すたびにこもる)。
// 遅れを動かしたときは、遅れの長さをなめらかに変える (テープのように音程が少しずれ、ぷつっとはしない)。

#include "rm_engine/audio/runtime/Effect.h"

#include <memory>
#include <span>

namespace rm::audio::dsp {

std::span<const EffectParam> DelayParams();  // time feedback mix damping
std::unique_ptr<Effect> CreateDelay();

}  // namespace rm::audio::dsp
