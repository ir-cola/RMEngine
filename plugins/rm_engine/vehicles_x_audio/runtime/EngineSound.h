#pragma once
// つなぎ 乗り物 × 音 - 部品「エンジンの音」(2026-12-11、乗り物の段階 ④)。同じ物の部品「音源」(ループ・始めから鳴らす)
// のピッチと音量を、毎フレーム乗り物の様子から決める: 車とバイクはエンジンの回転数、飛行機は推力。音そのもの・距離・
// 壁・ミキサーは音源のまま。

#include "core/reflect/Reflect.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"

namespace rm::vehicles_x_audio {

RM_STRUCT(Label="エンジンの音")
struct EngineSound {
    RM_PROPERTY(Edit, Label="アイドリングのピッチ", Tooltip="一番低い回転数 (飛行機: 推力 0) の時の、音源のピッチ", Min=0.05, Max=8, Step=0.01) float idlePitch = 0.7f;
    RM_PROPERTY(Edit, Label="一番高い回転のピッチ", Tooltip="一番高い回転数 (飛行機: 推力いっぱい) の時", Min=0.05, Max=8, Step=0.01) float topPitch = 2.0f;
    RM_PROPERTY(Edit, Label="アイドリングの音量", Min=0, Max=4, Step=0.01) float idleVolume = 0.4f;
    RM_PROPERTY(Edit, Label="一番高い回転の音量", Min=0, Max=4, Step=0.01) float topVolume = 1.0f;
    RM_PROPERTY(Edit, Label="誰も乗っていない時は鳴らさない", Tooltip="乗り降りで、乗っている人がいない間は音量 0") bool silentWhenEmpty = false;

    RM_TRANSIENT() bool toldNoSource = false;
};

struct EngineVoice {
    float pitch = 1;
    float volume = 1;
};
// 乗り物の今の様子での音源のピッチと音量 (純粋な計算)。回転 (0..1) = (回転数 - 一番低い) / (一番高い - 一番低い)、
// 飛行機は推力。その間をまっすぐ結ぶ。物理の中に無い (running でない) 乗り物はアイドリング。
EngineVoice EngineVoiceOf(const vehicles::Vehicle& v, const EngineSound& s);

}  // namespace rm::vehicles_x_audio
