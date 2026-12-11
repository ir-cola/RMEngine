// 立体音響 (HRTF) を鳴らす所 (docs/AUDIO_MIXER.md 9 章「鳴らす所」。AudioEngine) のテスト: 無音のエンジンの Render が、
// 空間の声を装置のときと同じ Spatializer に通す (HRTF: 右の音は右の耳が大きく・早い。使わない: 左右に振るだけ)、
// 同時に掛ける数の上限 (大きく聞こえる順・今掛かっている声のひいき)、SpatialOf の向きと hrtf、Hrtf() の状態、
// 前から聞こえる音の大きさ。計算そのもの (HrirAt・Spatializer・ChooseHrtf ...) は TestAudioHrtf.cpp。

#include "Test.h"

#include "rm_engine/audio/runtime/AudioEngine.h"
#include "rm_engine/audio/runtime/Hrtf.h"
#include "rm_engine/audio/runtime/Sound.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace rm;
using namespace rm::audio;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

constexpr double kFrame = 1.0 / 60.0;
constexpr size_t kClickAt = 4800;  // 音の中の「ぱちっ」の場所 (0.1 秒)

SoundSource Source(const std::vector<float>& samples, const std::string& key) {
    SoundSource s;
    s.bytes = std::make_shared<const std::string>(WriteWav16(samples, {48000, 1}));
    s.key = key;
    s.name = key + ".wav";
    return s;
}

// 1 秒の音: kClickAt に 1 つだけ大きな値。
SoundSource Click() {
    std::vector<float> s(48000, 0.f);
    s[kClickAt] = 0.9f;
    return Source(s, "click");
}

// 1 秒のループできる雑音 (決まった順の乱数。-0.5..0.5)。
SoundSource Noise() {
    std::vector<float> s(48000);
    uint32_t x = 12345;
    for (float& v : s) {
        x = x * 1664525u + 1013904223u;
        v = static_cast<float>(x >> 8) / static_cast<float>(1u << 24) - 0.5f;
    }
    return Source(s, "noise");
}

PlayParams Spatial(Vec3 position, bool loop = false) {
    PlayParams p;
    p.spatial = true;
    p.position = position;
    p.rolloff = Rolloff::None;  // (距離で小さくしない: 大きさは向きだけで決まる)
    p.hrtf = true;
    p.loop = loop;
    return p;
}

// 声が読み込まれて (Apply が向きを出して) 鳴り始めるまで Update をくり返す。Render は呼ばない (音の頭から聞けるように)。
bool WaitLoaded(AudioEngine& e, AudioEngine::VoiceId id) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < until) {
        if (e.SpatialOf(id).direction.distance > 0) return true;
        e.Update(0);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

struct Ears {
    size_t first[2] = {0, 0};  // 一番大きい値の場所 (フレーム)
    float energy[2] = {0, 0};
};
Ears Measure(const std::vector<float>& stereo) {
    Ears r;
    float peak[2] = {0, 0};
    for (size_t i = 0; i * 2 < stereo.size(); ++i)
        for (size_t e = 0; e < 2; ++e) {
            const float v = stereo[i * 2 + e];
            r.energy[e] += v * v;
            if (std::fabs(v) > peak[e]) {
                peak[e] = std::fabs(v);
                r.first[e] = i;
            }
        }
    return r;
}

// 頭から 0.2 秒 (ぱちっを含む) を Render した音 (ステレオ)。
std::vector<float> Render(AudioEngine& e, size_t frames = 9600) {
    std::vector<float> out(frames * AudioEngine::kRenderChannels);
    e.Render(frames, out.data());
    return out;
}

// 左右それぞれの RMS (ステレオ)。
void Rms(const std::vector<float>& stereo, float& left, float& right) {
    double l = 0, r = 0;
    const size_t n = stereo.size() / 2;
    for (size_t i = 0; i < n; ++i) {
        l += static_cast<double>(stereo[2 * i]) * stereo[2 * i];
        r += static_cast<double>(stereo[2 * i + 1]) * stereo[2 * i + 1];
    }
    left = static_cast<float>(std::sqrt(l / static_cast<double>(n)));
    right = static_cast<float>(std::sqrt(r / static_cast<double>(n)));
}

}  // namespace

RM_TEST(AudioHrtfEngine_RightSourceIsLouderAndEarlierOnTheRight) {
    // いつも使う: 右 (+X) の音は、右の耳が大きく、左の耳より早く (頭の幅のぶん: 0.3 ms 以上) 届く。
    AudioEngine e(true);
    e.SetHrtf(HrtfMode::On, 32);
    const auto id = e.Play(Click(), Spatial({5, 0, 0}));
    CHECK(WaitLoaded(e, id));
    const AudioEngine::SpatialFacts f = e.SpatialOf(id);
    CHECK(Near(f.direction.azimuth, 90, 0.01f) && Near(f.direction.elevation, 0, 0.01f) && Near(f.direction.distance, 5, 1e-4f) && f.hrtf == 1.f);
    const AudioEngine::HrtfStatus st = e.Hrtf();
    CHECK(st.mode == HrtfMode::On && st.active && st.voices == 1 && st.outChannels == 2 && !st.headphones);
    const Ears ears = Measure(Render(e));
    CHECK(ears.energy[1] > 4 * ears.energy[0]);
    CHECK(ears.first[0] >= ears.first[1] + 15);
    // 届くのはぱちっの後 (遅れは 0 以上で、測った応答の長さ (約 3 ms) より短い)。
    CHECK(ears.first[1] >= kClickAt && ears.first[1] < kClickAt + 150);
}

RM_TEST(AudioHrtfEngine_OffOnlyPans) {
    // 使わない: 左右に振るだけ (真右: 左は 0、右は遅れずにそのまま)。向きは出す。
    AudioEngine e(true);
    e.SetHrtf(HrtfMode::Off, 32);
    const auto id = e.Play(Click(), Spatial({5, 0, 0}));
    CHECK(WaitLoaded(e, id));
    const AudioEngine::SpatialFacts f = e.SpatialOf(id);
    CHECK(Near(f.direction.azimuth, 90, 0.01f) && f.hrtf == 0.f);
    const AudioEngine::HrtfStatus st = e.Hrtf();
    CHECK(st.mode == HrtfMode::Off && !st.active && st.voices == 0);
    const std::vector<float> out = Render(e);
    const Ears ears = Measure(out);
    CHECK(ears.energy[0] < 1e-8f && ears.first[1] == kClickAt && Near(out[kClickAt * 2 + 1], 0.9f, 1e-3f));
    // 自動: 無音のエンジンはヘッドホンと言われない → 掛けない。
    e.SetHrtf(HrtfMode::Auto, 32);
    e.Update(kFrame);
    CHECK(!e.Hrtf().active && e.Hrtf().voices == 0 && e.SpatialOf(id).hrtf == 0.f);
    // 音源の「立体音響」が切ってある声: いつも使うでも左右に振るだけ。
    AudioEngine e2(true);
    e2.SetHrtf(HrtfMode::On, 32);
    PlayParams p = Spatial({5, 0, 0});
    p.hrtf = false;
    const auto id2 = e2.Play(Click(), p);
    CHECK(WaitLoaded(e2, id2));
    CHECK(e2.SpatialOf(id2).hrtf == 0.f && e2.Hrtf().active && e2.Hrtf().voices == 0);
    const Ears ears2 = Measure(Render(e2));
    CHECK(ears2.energy[0] < 1e-8f && ears2.first[1] == kClickAt);
}

RM_TEST(AudioHrtfEngine_CapPicksTheLouder) {
    // 上限 1・声 2 つ: 大きく聞こえる方だけ。同じくらいになっても今掛かっている方のまま (ひいき)、ずっと小さくなれば入れ替わる。
    AudioEngine e(true);
    e.SetHrtf(HrtfMode::On, 1);
    PlayParams loud = Spatial({-5, 0, 0}, true);
    PlayParams quiet = Spatial({5, 0, 0}, true);
    quiet.volume = 0.3f;
    const auto a = e.Play(Noise(), loud);
    const auto b = e.Play(Noise(), quiet);
    CHECK(WaitLoaded(e, a) && WaitLoaded(e, b));
    e.Update(kFrame);
    CHECK(e.SpatialOf(a).hrtf == 1.f && e.SpatialOf(b).hrtf == 0.f && e.Hrtf().voices == 1);
    e.SetVolume(b, 1.1f);  // (1.1 < 1 × kHrtfKeep)
    e.Update(kFrame);
    CHECK(e.SpatialOf(a).hrtf == 1.f && e.SpatialOf(b).hrtf == 0.f);
    e.SetVolume(a, 0.2f);
    e.Update(kFrame);
    CHECK(e.SpatialOf(a).hrtf == 0.f && e.SpatialOf(b).hrtf == 1.f && e.Hrtf().voices == 1);
    // 上限 2: 両方。止めた声は数えない。
    e.SetHrtf(HrtfMode::On, 2);
    e.Update(kFrame);
    CHECK(e.SpatialOf(a).hrtf == 1.f && e.SpatialOf(b).hrtf == 1.f && e.Hrtf().voices == 2 && e.Hrtf().maxVoices == 2);
    e.Stop(a);
    e.Update(kFrame);
    CHECK(e.Hrtf().voices == 1);
}

RM_TEST(AudioHrtfEngine_DirectionFollowsListener) {
    // 聞く人が右 (+X) を向く: +X の音は前 (0 度)、+Y の音は真上、-Z の音は右 (90 度)。
    AudioEngine e(true);
    e.SetListener({0, 0, 0}, {1, 0, 0}, {0, 1, 0});
    const auto id = e.Play(Click(), Spatial({4, 0, 0}, true));
    CHECK(WaitLoaded(e, id));
    CHECK(Near(e.SpatialOf(id).direction.azimuth, 0, 0.01f) && Near(e.SpatialOf(id).direction.elevation, 0, 0.01f));
    e.SetPosition(id, {0, 3, 0});
    e.Update(kFrame);
    CHECK(Near(e.SpatialOf(id).direction.elevation, 90, 0.01f));
    e.SetPosition(id, {0, 0, -2});
    e.Update(kFrame);
    CHECK(Near(e.SpatialOf(id).direction.azimuth, 90, 0.01f) && Near(e.SpatialOf(id).direction.distance, 2, 1e-4f));
    // 空間でない声: 向きは出さない・掛けない (今までどおり左右に同じ大きさ)。
    PlayParams flat;
    flat.loop = true;
    flat.hrtf = true;
    const auto id2 = e.Play(Source(std::vector<float>(48000, 0.1f), "dc"), flat);
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!e.IsPlaying(id2) && std::chrono::steady_clock::now() < until) e.Update(0);
    e.Stop(id);
    e.Update(kFrame);
    for (int i = 0; i < 500 && e.Meter("master").peak < 0.05f; ++i) {
        e.Render(480);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    const std::vector<float> out = Render(e, 960);
    CHECK(e.SpatialOf(id2).hrtf == 0.f && e.SpatialOf(id2).direction.distance == 0.f);
    CHECK(Near(out[1900], 0.1f, 2e-3f) && Near(out[1901], 0.1f, 2e-3f));
}

RM_TEST(AudioHrtfEngine_FrontLoudness) {
    // 前の音: 左右に振る道は 0.707 ずつ (前の X3DAudio の 2 チャンネルの行列は直線で 0.5 ずつ。真横は どちらも 1 / 0)。
    // HRTF の道は、全方向の平均の力が左右に振るのと同じ (Hrtf.h) なので、前でも ±3 dB に入る。左右はほぼ同じ。
    float panL = 0, panR = 0, hrtfL = 0, hrtfR = 0;
    for (const HrtfMode mode : {HrtfMode::Off, HrtfMode::On}) {
        AudioEngine e(true);
        e.SetHrtf(mode, 32);
        const auto id = e.Play(Noise(), Spatial({0, 0, 5}, true));
        CHECK(WaitLoaded(e, id));
        e.Render(4800);  // (落ち着くまで)
        Rms(Render(e, 24000), mode == HrtfMode::Off ? panL : hrtfL, mode == HrtfMode::Off ? panR : hrtfR);
    }
    const float noiseRms = 0.5f / std::sqrt(3.f);  // (-0.5..0.5 の一様な雑音)
    CHECK(Near(panL, noiseRms * 0.70710678f, 2e-3f) && Near(panR, panL, 1e-4f));
    const float ratio = (hrtfL * hrtfL + hrtfR * hrtfR) / (panL * panL + panR * panR);
    CHECK(ratio > 0.5f && ratio < 2.f);
    CHECK(hrtfL > 0.8f * hrtfR && hrtfR > 0.8f * hrtfL);
}
