#pragma once
// つなぎ 乗り物 × 音 - 部品「自転車の音」(2026-12-17。docs/NEXT_DESIGN.md 18 章)。自転車の部品「乗り物」と一緒に付け、
// チェーンとタイヤの 2 つの音を、それぞれ指した物 (自転車の子など) の部品「音源」(ループ・始めから鳴らす) のピッチと
// 音量で鳴らし分ける。チェーン: こがずに走る間は空回りのカチカチ、こぐ間は小さく / タイヤ: 速いほど大きく高く。

#include "base/Ref.h"
#include "core/reflect/Reflect.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"
#include "rm_engine/vehicles_x_audio/runtime/EngineSound.h"

namespace rm::vehicles_x_audio {

RM_STRUCT(Label="自転車の音")
struct BicycleSound {
    RM_PROPERTY(Edit, Label="チェーンの音", Tooltip="部品「音源」(ループ・始めから鳴らす) の付いた物 (自転車の子など)。空: 鳴らさない") EntityRef chain;
    RM_PROPERTY(Edit, Label="タイヤの音", Tooltip="部品「音源」(ループ・始めから鳴らす) の付いた物。空: 鳴らさない") EntityRef tire;
    RM_PROPERTY(Edit, Label="空回りの音量", Tooltip="こがずに走る時のチェーンの音量", Min=0, Max=4, Step=0.01) float coastVolume = 0.7f;
    RM_PROPERTY(Edit, Label="こぐ時の音量", Tooltip="こいでいる時のチェーンの音量", Min=0, Max=4, Step=0.01) float pedalVolume = 0.2f;
    RM_PROPERTY(Edit, Label="タイヤの音量", Tooltip="最高速度の時の音量 (止まると 0)", Min=0, Max=4, Step=0.01) float tireVolume = 0.8f;
    RM_PROPERTY(Edit, Label="遅い時のピッチ", Tooltip="止まりかけの時の、2 つの音源のピッチ", Min=0.05, Max=8, Step=0.01) float slowPitch = 0.5f;
    RM_PROPERTY(Edit, Label="最高速度のピッチ", Tooltip="部品「乗り物」の最高速度の時", Min=0.05, Max=8, Step=0.01) float topPitch = 1.5f;

    RM_TRANSIENT() bool toldNoSource = false;
};

struct BicycleVoice {
    EngineVoice chain{1, 0};
    EngineVoice tire{1, 0};
};
// 自転車の今の様子での 2 つの音 (純粋な計算)。速さの割合 t = |速さ| ÷ 最高速度 (0..1) でピッチを結び、タイヤの音量は
// タイヤの音量 × t。チェーンは、こいでいる (こぐ速さ rpm > 0) ならこぐ時の音量、こいでいないなら空回りの音量に、
// 動き出し (1 m/s まで) で 0 から上げる係数を掛ける。物理の中に無い (running でない) 乗り物は音量 0。
BicycleVoice BicycleVoiceOf(const vehicles::Vehicle& v, const BicycleSound& s);

}  // namespace rm::vehicles_x_audio
