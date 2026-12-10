#pragma once
// 音 - 歪みの効果 (docs/AUDIO_MIXER.md 10 章。段階 ④ 色づけ): サチュレーター・オーバードライブ・ディストーション・
// ビットクラッシャー。
//
//   saturator   tanh のやわらかい曲線 (テープ風)。「温かさ」で上下を非対称にして偶数の倍音を足す
//   overdrive   真空管のアンプ風: 低い音を少し切ってから、上下で曲がり方が違う曲線 → 音色のローパス
//   distortion  型で硬さを選ぶ: 切る (かっちり切る) / ファズ (片側を強く切る) / 折り返す (大きい所が折れて戻る)
//   bitcrusher  わざと粗くする: ビット数を減らし (段々の音)、サンプルレートを下げる (同じ値を続ける)
//
// 歪みの 3 つは 4 倍の細かさで曲線に通す (Oversample.h。折り返しの雑音を抑える)。ビットクラッシャーは
// 粗さそのものが音なので、そのまま。非対称の曲線の後は直流を取る (DcBlocker)。

#include "rm_engine/audio/runtime/Effect.h"

#include <memory>
#include <span>

namespace rm::audio::dsp {

std::span<const EffectParam> SaturatorParams();   // drive warmth output mix
std::span<const EffectParam> OverdriveParams();   // drive tone output mix
std::span<const EffectParam> DistortionParams();  // type drive tone output mix
std::span<const EffectParam> BitcrusherParams();  // bits rate mix

std::unique_ptr<Effect> CreateSaturator();
std::unique_ptr<Effect> CreateOverdrive();
std::unique_ptr<Effect> CreateDistortion();
std::unique_ptr<Effect> CreateBitcrusher();

// 曲線 (1 サンプル。テストが形を見る)。
enum class DriveCurve : int { Saturate, Overdrive, Clip, Fuzz, Fold };
float DriveShape(DriveCurve curve, float x, float bias = 0.f);

}  // namespace rm::audio::dsp
