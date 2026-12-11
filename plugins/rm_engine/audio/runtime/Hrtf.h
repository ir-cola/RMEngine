#pragma once
// 音 - 立体音響 (HRTF。docs/AUDIO_MIXER.md 9 章。段階 ③)。ヘッドホンで、左右だけでなく上下・前後からも聞こえるように、
// 耳に届くまでの音の変わり方 (頭と耳の形で、方向ごとに違う) を声に掛ける。純粋 (XAudio2・装置・シーンを知らない。
// テスト tests/TestAudioHrtf.cpp)。AudioEngine が声ごとに使う。
//
//   データ     MIT Media Lab の KEMAR (頭の模型で測った 710 方向。third_party/KemarHrtf.inc。方位 0..180 度だけ測った物を、
//              左右を裏返して全周に)。方向ごとの 左右の耳のインパルス応答 (HRIR) を、始まりの遅れ (左右の耳に届く時間の差)
//              と、遅れを抜いて揃えた応答に分けて持つ (混ぜても形が崩れない)。全体の大きさは、全方向の平均の力が 1
//              (左右に振る PanOf と同じ大きさ) になるように
//   向き       仰角の輪 (下から) の上下 2 つ × それぞれ方位の両隣 = 多くて 4 点を重みで混ぜる (揃えた応答と遅れを別々に)
//   声         Spatializer: 1 チャンネル → 2 チャンネル。遅れ (小数のサンプル。線形補間) → 応答を畳み込む。向きが変わった
//              ブロックは前の向きと新しい向きの出力を混ぜ替える。HRTF ↔ 左右に振る (PanOf) の切り替えも混ぜ替える
//   選ぶ       ChooseHrtf: 同時に掛ける数の上限まで、大きく聞こえる順に (今掛かっている声を少しひいきする)
//
// Spatializer::Process はメモリを確保しない・ロックしない (音のスレッドで呼ぶ)。Prepare と Process は同じスレッドから。

#include "base/Math.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace rm::audio {

// いつ掛けるか (ゲームの設定の「立体音響」・スクリプト)。
enum class HrtfMode : uint8_t {
    Auto,  // 出す先がヘッドホンのとき
    On,    // いつも (出す先が 2 チャンネルなら)
    Off,
};
// 掛けるか: Off → false。On → 出す先が 2 チャンネル。Auto → 2 チャンネルで、ヘッドホン。
bool HrtfWanted(HrtfMode mode, bool headphones, int outChannels);

// 聞く人から見た向き。azimuth: 度 (0 = 前、90 = 右、-90 = 左、±180 = 後ろ。-180..180)。elevation: 度 (90 = 真上、
// -90 = 真下)。distance: 単位。
struct Direction {
    float azimuth = 0;
    float elevation = 0;
    float distance = 0;
};
// エンジンの空間 (左手系・Y が上。右 = cross(up, forward)) で、聞く人 (`listenerPos`・`forward`・`up`) から `source` への向き。
// 同じ場所: 前 (0, 0)。forward と up は長さ 1 でなくてよい (平行・0 なら前 = +Z、上 = +Y)。
Direction DirectionOf(Vec3 listenerPos, Vec3 forward, Vec3 up, Vec3 source);

// 左右に振る (HRTF を使わない声・切り替えの間): 等しい力 (left² + right² = 1)。p = sin(方位) × cos(仰角) を -1..1 として
// 角度 (p + 1) × π/4 の cos / sin。前・後ろ・真上: 0.7071 ずつ。真右: (0, 1)。
struct PanGains {
    float left = 0.70710678f;
    float right = 0.70710678f;
};
PanGains PanOf(Direction d);

// 方向 1 つの測った物: 方位・仰角 (度。方位は 0..360) と、耳 2 つ (0 = 左、1 = 右) の遅れ (サンプル) と揃えた応答 (長さ length)。
struct HrirPoint {
    float azimuth = 0;
    float elevation = 0;
    std::array<float, 2> delay{0, 0};
    std::array<std::vector<float>, 2> ir;
};
struct HrirSet {
    int sampleRate = 0;
    int length = 0;     // 応答の長さ (サンプル)
    float maxDelay = 0;  // 全部の点の遅れの最大 (サンプル)
    std::vector<HrirPoint> points;
    // 仰角の輪 (仰角の低い順): 同じ仰角の点の番号を方位の順に。
    struct Ring {
        float elevation = 0;
        std::vector<int> points;
    };
    std::vector<Ring> rings;
};

// 組み込みの KEMAR (44.1 kHz)。1 回だけ作って持つ (どのスレッドからでも)。
std::shared_ptr<const HrirSet> KemarHrirSet();
// KemarHrirSet を `sampleRate` にした物。レートごとに 1 回だけ作って持つ (どのスレッドからでも。音のスレッドでは呼ばない)。
std::shared_ptr<const HrirSet> KemarHrirSetAt(int sampleRate);
// サンプルレートを変える (窓付きの sinc。下げるときは新しいレートの半分より上を切る)。遅れはレートの比を掛け、応答の大きさは
// 周波数の応答が変わらないように。同じレート・0 以下: そのまま写す。
HrirSet ResampleHrirSet(const HrirSet& set, int sampleRate);
// 測った点と輪を並べ直し、maxDelay を出す (KemarHrirSet とテストが使う。points を足した後に呼ぶ)。
void BuildRings(HrirSet& set);

// 向き 1 つのインパルス応答 (HrirAt が書く)。
struct Hrir {
    std::array<float, 2> delay{0, 0};
    std::array<std::vector<float>, 2> ir;
};
// 向き (`azimuth`・`elevation`、度) の応答: 上下の輪のそれぞれ方位の両隣 (多くて 4 点) を重みで混ぜる。一番下の輪より下・
// 一番上より上: その輪。ir は set.length にそろえる (もうその長さなら、メモリを取らない)。点の無い set: 0 の応答。
void HrirAt(const HrirSet& set, float azimuth, float elevation, Hrir& out);

// 声 1 つの向き付け: 1 チャンネル → 2 チャンネル (左右のインターリーブ)。
//   HRTF   遅れ (小数のサンプル。線形補間) → 応答を畳み込む (直接)。向きが kTurnDegrees より変わったら新しい応答を作り、
//          そのブロック (kChunk フレームまで) の中で前の応答の出力から新しい応答の出力へ混ぜ替える
//   左右   PanOf。ブロックの中で直線で目標へ
//   切り替え HRTF ↔ 左右は kSwitchSeconds で混ぜ替える (SetTarget の hrtf。set が無ければいつも左右)
class Spatializer {
public:
    static constexpr int kChunk = 256;
    static constexpr float kTurnDegrees = 0.5f;
    static constexpr float kSwitchSeconds = 0.05f;

    // `set` は `sampleRate` と同じレートの物 (null: いつも左右に振る)。メモリはここで取る。
    void Prepare(std::shared_ptr<const HrirSet> set, int sampleRate);
    // 向きと、HRTF を掛けるか。どのスレッドからでも。
    void SetTarget(Direction d, bool hrtf);
    // `mono` (frames) を `stereo` (frames × 2。上書き) へ。mono と stereo は重ならないこと。
    void Process(const float* mono, int frames, float* stereo);
    // 記憶 (前の音・今の応答・混ぜ具合) を捨てる。次の Process は今の目標からすぐ始まる。
    void Reset();

    // テスト用 (Process と同じスレッドで読む): 今の HRTF の混ぜ具合 (0: 左右 .. 1: HRTF) と、今の応答を作った向き。
    float HrtfMix() const { return mix_; }
    Direction Current() const { return curDir_; }

private:
    // 応答 `h` で、今の塊 (work_ の hist_ 番目から n フレーム) を左右へ (out[2][n])。
    void Render(const Hrir& h, int n, float* outL, float* outR);

    std::atomic<float> azimuth_{0}, elevation_{0};
    std::atomic<bool> hrtf_{false};
    std::shared_ptr<const HrirSet> set_;
    int rate_ = 0;
    int hist_ = 0;              // 塊の前に残す前の音の数 (応答の長さ + 遅れの最大 + 余り)
    std::vector<float> work_;   // [前の音 hist_ | 塊 kChunk]
    std::vector<float> z_;      // 遅らせた音 (kChunk + 長さ - 1)
    std::vector<float> a_[2], b_[2];  // 今の応答・新しい応答の出力
    std::vector<float> rev_;    // 応答を逆に並べた物 (4 の倍数まで 0)
    Hrir cur_, next_;
    bool haveCur_ = false;
    Direction curDir_;
    PanGains pan_;
    bool panKnown_ = false;
    float mix_ = 0;
};

// 立体音響を掛ける声を選ぶ候補: 大きさ (聞こえる音量。距離・壁を掛けた物) と、今掛かっているか。
struct HrtfCandidate {
    float loudness = 0;
    bool current = false;
};
// 大きく聞こえる順に `cap` 個まで chosen を true に (chosen は candidates と同じ数)。今掛かっている声は kHrtfKeep 倍として
// 比べる (同じくらいの声で入れ替わりが続かない)。大きさ 0 以下は選ばない。同じ大きさは前の番号が先。
inline constexpr float kHrtfKeep = 1.25f;
void ChooseHrtf(std::span<const HrtfCandidate> candidates, int cap, std::span<bool> chosen);

}  // namespace rm::audio
