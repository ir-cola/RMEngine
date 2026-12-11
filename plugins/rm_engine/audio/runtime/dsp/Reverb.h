#pragma once
// 音 - リバーブ (reverb。docs/AUDIO_MIXER.md 3 章)。遅延線を並べた残響 (Schroeder / Moorer の形。Freeverb と同じ並び):
// 左右それぞれ 8 本の「くし形フィルター」(遅れて戻る音。戻りの中に高い音を弱めるローパス) を足し、4 段の
// 「全域通過フィルター」で音を細かく散らす。右は遅れを少しずらして左右を違う響きにする (広がり)。
//
//   型      遅れの長さと散らし方を変える (部屋: 短い・ホール: 長い・洞窟: とても長く粗い・板: 短く濃く明るい)
//   大きさ  遅れの長さに掛ける倍率
//   残る長さ くし形の戻りの量を、音が 60 dB 小さくなるまでの秒数 (RT60) から決める
//   入力はチャンネルを混ぜて 1 つにし、出力は偶数のチャンネルに左、奇数に右の響きを足す

#include "rm_engine/audio/runtime/Effect.h"

#include <memory>
#include <span>

namespace rm::audio::dsp {

std::span<const EffectParam> ReverbParams();  // type size decay damping predelay mix
std::unique_ptr<Effect> CreateReverb();

}  // namespace rm::audio::dsp
