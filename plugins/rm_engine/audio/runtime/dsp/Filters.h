#pragma once
// 音 - 音色の効果 (docs/AUDIO_MIXER.md 3 章): イコライザー (eq)・ハイパス (highpass)・ローパス (lowpass)。
// どれも双二次フィルター (Biquad.h) を並べた物。値の変化は 16 フレームごとに少しずつ近づけて係数を作り直す。

#include "rm_engine/audio/runtime/Effect.h"

#include <memory>
#include <span>

namespace rm::audio::dsp {

// 欄の並び (Effect.h の EffectKind::params)。
std::span<const EffectParam> EqParams();        // lowFreq lowGain midFreq midGain midQ highFreq highGain
std::span<const EffectParam> HighpassParams();  // freq q
std::span<const EffectParam> LowpassParams();   // freq q

std::unique_ptr<Effect> CreateEq();
std::unique_ptr<Effect> CreateHighpass();
std::unique_ptr<Effect> CreateLowpass();

}  // namespace rm::audio::dsp
