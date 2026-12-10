#pragma once
// 音 - 強さの効果 (docs/AUDIO_MIXER.md 3 章): コンプレッサー・リミッター・ダッキング。どれも「包絡線の追従」:
// 音の大きさを測り、下げる量 (dB) を立ち上がり・戻りの速さでなめらかに追いかけて、音に掛ける。
//
//   compressor  チャンネルの最大 (ピーク・左右で同じ量) をしきい値・比・ひざの曲線 (CompressorCurveDb) に通す
//   limiter     5 ms 先を読む: 音を 5 ms 遅らせ、その間に来る一番大きな音で上限を超えない倍率を先に下げておく
//               (窓の最小値 → 戻り → 5 ms の平均。平均は窓の最小値より上にならないので、上限を超えない)
//   ducking     ほかのバス (鍵) の直前のブロックの大きさ (EffectContext::BusLevel) がしきい値を超えると下げる
//   maximizer   持ち上げる量だけ大きくしてから、リミッターと同じ先読みで上限を超えないように抑える。抑えは速い段
//               (戻り 10 ms) と遅い段 (下げる 30 ms・戻り = 欄) の小さい方 (続く大きな音は遅い段がならす。段階 ⑤)

#include "rm_engine/audio/runtime/Effect.h"

#include <memory>
#include <span>

namespace rm::audio::dsp {

std::span<const EffectParam> CompressorParams();  // threshold ratio attack release knee makeup
std::span<const EffectParam> LimiterParams();     // ceiling release
std::span<const EffectParam> DuckingParams();     // key depth threshold attack release
std::span<const EffectParam> MaximizerParams();   // gain ceiling release

std::unique_ptr<Effect> CreateCompressor();
std::unique_ptr<Effect> CreateLimiter();
std::unique_ptr<Effect> CreateDucking();
std::unique_ptr<Effect> CreateMaximizer();

// コンプレッサーの静的な曲線: 入る大きさ (dB) → 出る大きさ (dB)。ひざ (幅 kneeDb) の中は 2 次の曲線でつなぐ
// (Giannoulis, Massberg, Reiss 2012 の式)。
float CompressorCurveDb(float inDb, float thresholdDb, float ratio, float kneeDb);

// リミッターの先読みの長さ (秒)。
inline constexpr double kLimiterLookahead = 0.005;

}  // namespace rm::audio::dsp
