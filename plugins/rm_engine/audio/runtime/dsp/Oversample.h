#pragma once
// 音 - 4 倍のオーバーサンプリング (docs/AUDIO_MIXER.md 10 章)。歪み (サチュレーター・オーバードライブ・
// ディストーション) は音に新しい高い倍音を足す。そのままの細かさで計算すると、ナイキスト (サンプルレートの半分)
// より上の倍音が下へ折り返して、元の音と関係ない高さのザラつき (エイリアス) になる。そこで 1 サンプルを 4 つに
// 増やし (Up)、4 倍の細かさで歪ませ、高い音を切ってから 1 つに戻す (Down)。
//
// 増やす・戻すフィルターは同じ窓付きの sinc (カイザー窓、129 点、4 倍の細かさで元のナイキストの所を切る)。
// 直線位相なので、通すと決まった数だけ遅れる (Latency: 元の細かさで 32 サンプル)。元の音と混ぜる効果は、
// 元の音も同じだけ遅らせて混ぜる (ずれると、くし形に音が欠ける)。

#include "rm_engine/audio/runtime/dsp/DspCommon.h"

#include <array>
#include <vector>

namespace rm::audio::dsp {

inline constexpr int kOversample = 4;

class Oversampler4 {
public:
    static constexpr int kTaps = 132;                   // 129 点 + 0 を 3 つ (4 で割り切れるように)
    static constexpr int kPhaseTaps = kTaps / kOversample;
    static constexpr int kLatency = 32;                 // 元の細かさのサンプル数 (128 ÷ 4)

    void Prepare(int channels);
    void Reset();
    // チャンネル `c` に元の 1 サンプルを入れ、4 倍の細かさの 4 サンプルを `out` に。
    void Up(int c, float x, float* out);
    // チャンネル `c` に 4 倍の細かさの 4 サンプルを入れ、元の細かさの 1 サンプルを返す。
    float Down(int c, const float* in);

    // フィルターの係数 (テストが周波数の応答を見る)。
    static const std::array<float, kTaps>& Kernel();

private:
    struct Channel {
        std::array<float, kPhaseTaps * 2> upHistory{};  // 元の細かさの入力 (2 回書いて続けて読む輪)
        std::array<float, kTaps * 2> downHistory{};     // 4 倍の細かさの入力
        int upPos = 0, downPos = 0;
    };
    std::vector<Channel> channels_;
};

}  // namespace rm::audio::dsp
