#pragma once
// 音 - 小さい音を下げる効果 (docs/AUDIO_MIXER.md 11 章。段階 ⑤ 音の強さ): ノイズゲート・エキスパンダー・ディエッサー。
// どれも「大きさを測って、下げる量 (dB) を開く・閉じる速さで追いかける」包絡線の追従 (Dynamics.h と同じ考え)。
//
//   gate      測った大きさがしきい値より上で開く (そのまま)、下で閉じる (下げる量だけ下げる)。閉じるのは
//             しきい値より 4 dB 下 (ヒステリシス: しきい値のまわりでパタパタしない) で、保つ時間が過ぎてから
//   expander  しきい値より下の音を、比の分だけさらに小さくする (下に 1 dB → (比 − 1) dB 下げる。下げる量で止める)
//   deesser   声の「サ・シ」の耳に刺さる高い音だけを下げる。周波数より上 (2 次のハイパス) の大きさを測り、しきい値を
//             超えた分を 4:1 で縮める量 (下げる量で止める) だけ、その周波数の高い棚 (RBJ の high shelf) を下げる
//             (0 dB の棚は元のまま通す。低い所と高い所に分けて足し直す形は位相で打ち消し合い、下げすぎるので使わない)
//
// ゲートとエキスパンダーの「鍵のバス」: なし (既定) なら自分の音の大きさ、選べばそのバスの直前のブロックの大きさで
// 開け閉めする (ダッキングと同じ EffectContext::BusLevel。1 ブロック (約 10 ms) 遅れる)。

#include "rm_engine/audio/runtime/Effect.h"

#include <memory>
#include <span>

namespace rm::audio::dsp {

std::span<const EffectParam> GateParams();      // key threshold range attack hold release
std::span<const EffectParam> ExpanderParams();  // key threshold ratio range attack release
std::span<const EffectParam> DeesserParams();   // freq threshold range

std::unique_ptr<Effect> CreateGate();
std::unique_ptr<Effect> CreateExpander();
std::unique_ptr<Effect> CreateDeesser();

// ゲートが閉じるのは、しきい値よりこれだけ下 (dB)。
inline constexpr float kGateHysteresisDb = 4.f;
// エキスパンダーの静的な曲線: 入る大きさ (dB) → 下げる量 (dB、0 以下)。
float ExpanderReductionDb(float inDb, float thresholdDb, float ratio, float rangeDb);

}  // namespace rm::audio::dsp
