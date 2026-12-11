// 声ごとの空間の計算 (docs/AUDIO_MIXER.md 8 章「鳴らす所」) のテスト: こもり (VoiceFilter: 高い音を削る・素通し・
// 変わり目でぷつっと鳴らない)、無音のエンジンの声 (小さくなり方・空気のこもり・壁 (SetOcclusion)・ドップラー (速さは
// エンジンが場所から出す・瞬間移動は 0)・Render が同じこもりとピッチを使う)、既定の PlayParams は今までと同じ音。
// 式そのもの (RolloffGain・AirCutoffHz・DopplerRatio ...) は TestAudioSpatial.cpp。

#include "Test.h"

#include "rm_engine/audio/runtime/AudioEngine.h"
#include "rm_engine/audio/runtime/Mixer.h"
#include "rm_engine/audio/runtime/Sound.h"
#include "rm_engine/audio/runtime/Spatial.h"
#include "rm_engine/audio/runtime/VoiceFilter.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>

using namespace rm;
using namespace rm::audio;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

constexpr double kTwoPi = 6.28318530717958647692;
constexpr double kFrame = 1.0 / 60.0;

// `hz` の正弦波 (48 kHz モノラル)。
std::vector<float> Sine(double hz, size_t frames, float amp = 0.5f) {
    std::vector<float> s(frames);
    for (size_t i = 0; i < frames; ++i) s[i] = amp * static_cast<float>(std::sin(kTwoPi * hz * static_cast<double>(i) / 48000.0));
    return s;
}

// `from` から後ろの、`stride` おきの RMS (ステレオの左だけ: stride 2)。
float Rms(std::span<const float> s, size_t from = 0, size_t stride = 1) {
    double sum = 0;
    size_t n = 0;
    for (size_t i = from; i < s.size(); i += stride, ++n) sum += static_cast<double>(s[i]) * s[i];
    return n ? static_cast<float>(std::sqrt(sum / static_cast<double>(n))) : 0.f;
}

// 480 フレーム (10 ms) ずつ通す (音のスレッドと同じ細かさ)。
void Filter(VoiceFilter& f, std::vector<float>& s, size_t block = 480) {
    for (size_t at = 0; at < s.size(); at += block) f.Process(s.data() + at, static_cast<int>(std::min(block, s.size() - at)));
}

// 1 秒のループできる音 (48 kHz モノラル。周波数は 1 Hz の倍数にする: つなぎ目がなめらか)。
SoundSource Source(const std::vector<float>& samples, const std::string& key) {
    SoundSource s;
    s.bytes = std::make_shared<const std::string>(WriteWav16(samples, {48000, 1}));
    s.key = key;
    s.name = key + ".wav";
    return s;
}

PlayParams Looping(Vec3 position) {
    PlayParams p;
    p.loop = true;
    p.spatial = true;
    p.position = position;
    return p;
}

// 無音のエンジンで、声が読み込まれて全体のメーターが動くまで Update と Render をくり返す。
bool WaitLoaded(AudioEngine& e) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < until) {
        e.Update(kFrame);
        e.Render(480);
        if (e.Meter(kMasterBusId).peak > 1e-4f) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

// 落ち着くまで (0.1 秒) 鳴らしてから、0.1 秒分の出てきた音 (ステレオ)。
std::vector<float> Listen(AudioEngine& e) {
    e.Render(4800);
    std::vector<float> out(4800 * AudioEngine::kRenderChannels);
    e.Render(4800, out.data());
    return out;
}

}  // namespace

RM_TEST(AudioVoice_Filter_CutsHighPassesLow) {
    // こもらない (kOpenHz): 計算しない (そのまま)。
    VoiceFilter open;
    open.Prepare(48000, 1);
    std::vector<float> high = Sine(8000, 9600);
    const std::vector<float> highIn = high;
    Filter(open, high);
    CHECK(high == highIn && !open.Active());
    // 1 kHz: 8 kHz は強く削れる (2 次: 3 オクターブで約 -36 dB)、200 Hz はほぼ通る。
    VoiceFilter cut;
    cut.Prepare(48000, 1);
    cut.SetCutoff(1000);
    Filter(cut, high);
    CHECK(cut.Active() && Near(cut.Cutoff(), 1000, 1));
    CHECK(Rms(high, 4800) < 0.05f * Rms(highIn, 4800));
    VoiceFilter cut2;
    cut2.Prepare(48000, 1);
    cut2.SetCutoff(1000);
    std::vector<float> low = Sine(200, 9600);
    const std::vector<float> lowIn = low;
    Filter(cut2, low);
    CHECK(Rms(low, 4800) > 0.9f * Rms(lowIn, 4800));
    // 10 チャンネル: 8 チャンネルまでは削る、それを超える分は素通し (とても高い音 = 1 フレームおきに ±)。
    VoiceFilter many;
    many.Prepare(48000, 10);
    many.SetCutoff(500);
    std::vector<float> wide(4800 * 10);
    for (size_t i = 0; i < wide.size(); ++i) wide[i] = (i / 10) % 2 ? 0.25f : -0.25f;
    const std::vector<float> wideIn = wide;
    many.Process(wide.data(), 4800);
    auto channelRms = [&](const std::vector<float>& s, size_t c) {
        double sum = 0;
        for (size_t f = 2400; f < 4800; ++f) sum += static_cast<double>(s[f * 10 + c]) * s[f * 10 + c];
        return static_cast<float>(std::sqrt(sum / 2400));
    };
    CHECK(channelRms(wide, 0) < 0.01f && channelRms(wide, 7) < 0.01f && channelRms(wide, 8) == channelRms(wideIn, 8) && channelRms(wide, 9) == 0.25f);
    // 変なもの: NaN の周波数はこもらない、長さ 0・null は何もしない。
    VoiceFilter odd;
    odd.Prepare(48000, 1);
    odd.SetCutoff(std::nanf(""));
    CHECK(odd.TargetCutoff() == kOpenHz);
    odd.Process(nullptr, 100);
    odd.Process(high.data(), 0);
    CHECK(!odd.Active());
}

RM_TEST(AudioVoice_Filter_NoClicksWhenChanging) {
    // 440 Hz (振幅 0.5) を通しながら、周波数を急に変える (入る・下げる・出る・また入る)。となりのサンプルの差は、元の
    // 正弦波の差 (約 0.029) から大きく外れない (ぷつっと鳴らない)。
    VoiceFilter f;
    f.Prepare(48000, 1);
    const std::vector<float> in = Sine(440, 48000);
    std::vector<float> s = in;
    float maxStep = 0, prev = 0;
    bool leftWhenOpen = false;
    for (size_t block = 0; block < 100; ++block) {
        if (block == 10) f.SetCutoff(500);
        if (block == 30) f.SetCutoff(150);
        if (block == 50) f.SetCutoff(kOpenHz);
        if (block == 70) leftWhenOpen = !f.Active();  // (出た: もう素通し)
        if (block == 80) f.SetCutoff(300);
        float* p = s.data() + block * 480;
        f.Process(p, 480);
        for (size_t i = 0; i < 480; ++i) {
            if (block + i > 0) maxStep = std::max(maxStep, std::fabs(p[i] - prev));
            prev = p[i];
        }
    }
    CHECK(maxStep < 0.06f);
    CHECK(leftWhenOpen);
    // 出ている間 (60..79) は元の音のまま。
    CHECK(std::equal(s.begin() + 60 * 480, s.begin() + 80 * 480, in.begin() + 60 * 480));
}

RM_TEST(AudioVoice_Engine_DefaultsSoundAsBefore) {
    // 既定の PlayParams (現実・空気 0・ドップラー 0): 距離の大きさは今までの DistanceGain、こもらない、ピッチそのまま。
    AudioEngine e(true);
    const auto id = e.Play(Source(std::vector<float>(48000, 0.1f), "dc"), Looping({0, 0, 7}));
    CHECK(WaitLoaded(e));
    const AudioEngine::SpatialFacts f = e.SpatialOf(id);
    CHECK(Near(f.distanceGain, DistanceGain(7, 1, 30), 1e-6f) && f.cutoffHz == kOpenHz && f.doppler == 1.f && f.wall == Muffle{});
    // 空間の声は装置のときと同じ向き付けを通る (段階 ③): 前は左右に 0.707 ずつ (PanOf。自動 = ヘッドホンでないので HRTF 無し)。
    const std::vector<float> out = Listen(e);
    CHECK(Near(out[0], 0.1f * DistanceGain(7, 1, 30) * 0.70710678f, 2e-3f) && Near(out.back(), out[0], 1e-5f));
    // 無い声: 既定のまま。
    CHECK(e.SpatialOf(9999).distanceGain == 1.f && e.SpatialOf(9999).cutoffHz == kOpenHz);
}

RM_TEST(AudioVoice_Engine_AirAndRolloff) {
    // 遠く (聞こえなくなる距離のすぐ手前) で、小さくなり方「なし」・空気 1: 大きさは 1 のまま、こもりは kAirFarHz 近く。
    AudioEngine e(true);
    PlayParams p = Looping({0, 0, 29.9f});
    p.rolloff = Rolloff::None;
    p.airAbsorption = 1;
    const auto id = e.Play(Source(Sine(8000, 48000), "hi"), p);
    CHECK(WaitLoaded(e));
    AudioEngine::SpatialFacts f = e.SpatialOf(id);
    CHECK(f.distanceGain == 1.f && Near(f.cutoffHz, AirCutoffHz(29.9f, 30, 1), 0.5f) && f.cutoffHz < kAirFarHz * 1.02f);
    const float muffled = Rms(Listen(e), 0, 2);
    // 空気 0 (鳴らし直さずに): こもらない。8 kHz はこもったときよりずっと大きい。
    p.airAbsorption = 0;
    e.SetDistanceModel(id, p);
    e.Update(kFrame);
    f = e.SpatialOf(id);
    CHECK(f.cutoffHz == kOpenHz && f.distanceGain == 1.f);
    const float clear = Rms(Listen(e), 0, 2);
    CHECK(clear > 0.2f && muffled < 0.15f * clear);  // (前の音: 左は 0.354 × 0.707)
    // 自分で描く曲線: 距離の割合で読む。
    p.rolloff = Rolloff::Custom;
    p.curve = {{0, 1}, {1, 0.2f}};
    e.SetPosition(id, {0, 0, 15});
    e.SetDistanceModel(id, p);
    e.Update(kFrame);
    CHECK(Near(e.SpatialOf(id).distanceGain, 0.6f));
}

RM_TEST(AudioVoice_Engine_Occlusion) {
    AudioEngine e(true);
    PlayParams p = Looping({0, 0, 2});
    p.rolloff = Rolloff::None;
    const auto id = e.Play(Source(Sine(8000, 48000), "hi"), p);
    CHECK(WaitLoaded(e));
    const float before = Rms(Listen(e), 0, 2);
    // 壁: 次の Update で掛かる。音量は倍率、こもりは空気 (0: 開いている) と壁の小さい方。
    const Muffle wall{0.35f, kOccludedHz};
    e.SetOcclusion(id, wall);
    CHECK(e.SpatialOf(id).wall == Muffle{});
    e.Update(kFrame);
    const AudioEngine::SpatialFacts f = e.SpatialOf(id);
    CHECK(f.wall == wall && f.cutoffHz == kOccludedHz && f.distanceGain == 1.f);
    const float after = Rms(Listen(e), 0, 2);
    CHECK(before > 0.2f && after < 0.05f * before);  // (前の音: 左は 0.354 × 0.707)
    // 空気のほうが低ければ空気。
    p.airAbsorption = 1;
    p.position = {0, 0, 29};
    e.SetPosition(id, p.position);
    e.SetDistanceModel(id, p);
    e.Update(kFrame);
    CHECK(Near(e.SpatialOf(id).cutoffHz, std::min(AirCutoffHz(29, 30, 1), kOccludedHz), 0.5f));
    // 空間でない声にも壁は掛かる (距離・空気は無い)。変な値は直す。
    PlayParams flat;
    flat.loop = true;
    const auto id2 = e.Play(Source(Sine(8000, 48000), "hi"), flat);
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (e.SpatialOf(id2).cutoffHz == kOpenHz && std::chrono::steady_clock::now() < until) {
        e.SetOcclusion(id2, {std::nanf(""), 2000});
        e.Update(kFrame);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(e.SpatialOf(id2).cutoffHz == 2000.f && e.SpatialOf(id2).wall.gain == 1.f && e.SpatialOf(id2).distanceGain == 1.f);
}

RM_TEST(AudioVoice_Engine_Doppler) {
    // 1 kHz の音。音源が 30 単位 / 秒で近づく → ピッチが上がる。離れる → 下がる。瞬間移動 → 1。
    AudioEngine e(true);
    PlayParams p = Looping({0, 0, 60});
    p.rolloff = Rolloff::None;
    p.doppler = 1;
    const auto id = e.Play(Source(Sine(1000, 48000), "k"), p);
    CHECK(WaitLoaded(e));
    CHECK(e.SpatialOf(id).doppler == 1.f);  // (止まっている)
    Vec3 at = p.position;
    auto move = [&](float speed, int frames) {
        for (int i = 0; i < frames; ++i) {
            at.z += speed * static_cast<float>(kFrame);
            e.SetPosition(id, at);
            e.Update(kFrame);
        }
    };
    move(-30, 40);
    const float toward = e.SpatialOf(id).doppler;
    CHECK(toward > 1.05f && Near(toward, DopplerRatio(at, {0, 0, -30}, {0, 0, 0}, {0, 0, 0}, 1), 0.01f));
    // 無音の Render も同じピッチで読む: 0.1 秒の 1 kHz の 0 をまたぐ数 (200) が倍率のぶん増える。
    const std::vector<float> out = Listen(e);
    int crossings = 0;
    for (size_t i = 2; i < out.size(); i += 2) crossings += (out[i - 2] < 0) != (out[i] < 0);
    CHECK(std::abs(static_cast<float>(crossings) - 200.f * toward) <= 4.f);
    move(30, 40);
    const float away = e.SpatialOf(id).doppler;
    CHECK(away < 0.95f && Near(away, DopplerRatio(at, {0, 0, 30}, {0, 0, 0}, {0, 0, 0}, 1), 0.01f));
    // 瞬間移動 (1 フレームで 1000 単位): そのフレームの速さは 0。
    at.z += 1000;
    e.SetPosition(id, at);
    e.Update(kFrame);
    CHECK(e.SpatialOf(id).doppler == 1.f);
    // 聞く人が近づく (音源は止まっている): 上がる。強さ 0: いつも 1。
    for (int i = 0; i < 40; ++i) {
        e.SetListener({0, 0, 30.f * static_cast<float>(kFrame) * static_cast<float>(i + 1)}, {0, 0, 1}, {0, 1, 0});
        e.Update(kFrame);
    }
    CHECK(e.SpatialOf(id).doppler > 1.05f);
    p.doppler = 0;
    p.position = at;
    e.SetDistanceModel(id, p);
    e.Update(kFrame);
    CHECK(e.SpatialOf(id).doppler == 1.f);
}
