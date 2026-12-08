#pragma once
// 音 - 声ごとのこもり (docs/AUDIO_MIXER.md 8 章「鳴らす所」)。声 (鳴っている音 1 つ) の音を、その場で 2 次のローパス
// (dsp/Biquad.h の双二次フィルター。Q = 0.7071) に通す。純粋 (XAudio2 を知らない。テスト tests/TestAudioVoice.cpp)。
//
//   周波数     ゲームのスレッドが SetCutoff で atomic に書き、音のスレッドがブロックの中で滑らかに (対数で約 20 ms) 近づける
//   素通し     周波数が kOpenHz 以上: 計算しない (声のほとんどはこれ)。こもる / こもらないの変わり目は、元の音と
//              フィルターを通した音を約 10 ms で混ぜ替える (ぷつっと鳴らない)。こもらなくなるときは、先に周波数を上まで
//              戻してから混ぜ替える
//   使う所     装置のあるとき: 声 (ソースボイス) の差し込み口 (AudioEngine.cpp の VoiceXapo。その音のサンプルレートと
//              チャンネル数)。無音の Render: 声を混ぜる前 (kRenderRate・kRenderChannels)。計算は同じこの 1 本
//
// Process はメモリを確保しない・ロックしない (音のスレッドで呼ぶ)。Prepare と Process は同じ 1 つのスレッドから。

#include "rm_engine/audio/runtime/Spatial.h"
#include "rm_engine/audio/runtime/dsp/Biquad.h"

#include <array>
#include <atomic>

namespace rm::audio {

class VoiceFilter {
public:
    // 計算するチャンネルの上限 (音を読める上限 SoundBudget::maxChannels と同じ 8)。それより多いチャンネルは素通し。
    static constexpr int kMaxChannels = 8;

    // サンプルレートとチャンネル数 (変わったときだけ記憶を捨てる)。
    void Prepare(int sampleRate, int channels);
    // こもりの周波数 (Hz。kOpenHz 以上: こもらない)。どのスレッドからでも。
    void SetCutoff(float hz);
    float TargetCutoff() const { return target_.load(std::memory_order_relaxed); }
    // 今の滑らかにした周波数と、フィルターを通しているか (テスト用。Process と同じスレッドで読む)。
    float Cutoff() const { return cutoff_; }
    bool Active() const { return active_; }
    // その場で計算する (`samples` は frames × channels のインターリーブ)。
    void Process(float* samples, int frames);
    void Reset();

private:
    std::atomic<float> target_{kOpenHz};
    int rate_ = 0, channels_ = 0;
    float cutoff_ = kOpenHz;  // 滑らかにした周波数
    float mix_ = 0;           // 0: 元の音 .. 1: フィルターを通した音
    bool active_ = false;     // false: 素通し (記憶は 0)
    dsp::BiquadCoefs coefs_;
    float coefsHz_ = 0;       // coefs_ を作った周波数
    std::array<dsp::BiquadState, kMaxChannels> state_{};
};

}  // namespace rm::audio
