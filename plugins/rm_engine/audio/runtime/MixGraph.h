#pragma once
// 音 - ミキサーを鳴らす形 (docs/AUDIO_MIXER.md 4 章): ミキサーのデータ (Mixer.h) から作る、バスごとの計算の並び。
// XAudio2 を知らない (純粋): 装置があるときは AudioEngine がバスごとのサブミックスの差し込み口 (XAPO) から Process を
// 呼び、無音のとき (装置が無い・テスト) は AudioEngine::Render が同じ Process を呼ぶ (計算は 1 本)。
//
//   バス 1 つの 1 ブロック (Process)   効果を上から順に → 音量 (フェーダー × 消音 × 遊ぶ人の音量。ブロックの中で
//                                     滑らかに) → メーター (ピーク・RMS)。メーターはフェーダーの後 (聞こえる大きさ)
//   サイドチェイン                     効果の EffectContext::BusLevel は、ほかのバスの直前のブロックのピーク
//                                     (1 ブロック遅れてよい。木の深い方から先に計算するので、子のバスはたいてい今のもの)
//
// スレッド:
//   ゲームのスレッド   作る (形が変わった: AudioEngine が作り直す)・Update (値だけ)・メーターを読む
//   音のスレッド       Process
// 2 つの間は atomic だけ (ロックで待たない・メモリを取らない。効果の値の数は作ったときに決まる)。値は 1 つずつ渡るので、
// 1 ブロックだけ新しい値と古い値が混ざることがある (次のブロックでそろう)。

#include "rm_engine/audio/runtime/Effect.h"
#include "rm_engine/audio/runtime/Mixer.h"

#include <atomic>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rm::audio {

// 1 つのバスのメーター (倍率。1 = 0 dBFS)。ピークは聞こえた最大から少しずつ下がる (約 0.3 秒)、RMS は約 0.3 秒の平均。
struct BusMeter {
    std::string id;
    float peak = 0, rms = 0;
};

// 遊ぶ人の音量 (ゲームの設定の「音量」・スクリプトの rm::Audio::SetVolume): 全体 → master、BGM → music、効果音 → effects。
struct PlayerVolumes {
    float master = 1, music = 1, effects = 1;
    bool operator==(const PlayerVolumes&) const = default;
};

class MixGraph {
public:
    // 形: バスの id と親と、効果の種類の並び。同じ形なら Update で済む (違えば作り直す)。
    static std::string ShapeOf(const Mixer& mixer);

    // `mixer` は RepairMixer 済みのもの (一番上が master)。知らない種類 (と作れない種類) の id は `unknown` に入る
    // (その効果は音をそのまま通す)。効果は Prepare(sampleRate, channels) してから値を渡してある。
    MixGraph(const Mixer& mixer, const EffectLookup& lookup, int sampleRate, int channels, std::vector<std::string>* unknown = nullptr);
    ~MixGraph();
    MixGraph(const MixGraph&) = delete;
    MixGraph& operator=(const MixGraph&) = delete;

    const std::string& Shape() const { return shape_; }
    int SampleRate() const { return rate_; }
    int Channels() const { return channels_; }

    // 値だけを渡す (ゲームのスレッド。形は同じであること): バスの音量・消音、効果の使う・値。
    void Update(const Mixer& mixer, const PlayerVolumes& players);

    int Count() const { return static_cast<int>(buses_.size()); }
    const std::string& Id(int bus) const;
    int Parent(int bus) const;  // -1: 一番上
    int Depth(int bus) const;   // 一番上が 0
    int MaxDepth() const { return maxDepth_; }
    int Find(std::string_view id) const;  // -1: 無い
    // 計算する順: 深いバスから (子は親より先)。
    std::span<const int> Order() const { return order_; }

    // 音のスレッド: バス `bus` の 1 ブロック (交互の float、channels 個ずつ。その場で書き換える)。
    void Process(int bus, float* samples, int frames);

    // メーター (どのスレッドからでも)。
    float Peak(int bus) const;
    float Rms(int bus) const;
    float BlockPeak(int bus) const;  // 直前のブロックのピーク (サイドチェインの鍵)
    std::vector<BusMeter> Meters() const;
    // バス `bus` の `slot` 番目の効果の見せる値 (Effect::Readout。どのスレッドからでも)。入れた数 (無い: 0)。
    int Readout(int bus, int slot, std::span<float> out) const;

    // AudioEngine::Render が使う、バスごとの置き場 (ゲームのスレッド。作ったときに `frames` フレーム分を取る)。
    std::span<float> Scratch(int bus, size_t frames);

private:
    struct Slot;
    struct Bus;
    std::vector<std::unique_ptr<Bus>> buses_;
    std::vector<int> order_;
    std::string shape_;
    int rate_ = 48000, channels_ = 2, maxDepth_ = 0;
};

}  // namespace rm::audio
