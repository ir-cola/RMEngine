#include "rm_engine/audio/runtime/VoiceFilter.h"

#include "rm_engine/audio/runtime/dsp/DspCommon.h"

#include <algorithm>
#include <cmath>

namespace rm::audio {

namespace {

constexpr int kStep = 32;            // 周波数を変える細かさ (フレーム。係数はこの歩みごとに作り直す)
constexpr double kGlideMs = 8.0;     // 周波数の追従の時定数 (約 20 ms で 90% 近づく)
constexpr double kFadeMs = 10.0;     // 元の音とフィルターの音の混ぜ替え (直線)
constexpr double kQ = 0.70710678;    // 2 次のバターワース (山なし)
constexpr float kLowestHz = 10.f;

}  // namespace

void VoiceFilter::Prepare(int sampleRate, int channels) {
    if (sampleRate == rate_ && channels == channels_) return;
    rate_ = sampleRate;
    channels_ = channels;
    Reset();
}

void VoiceFilter::SetCutoff(float hz) {
    const float v = std::isfinite(hz) ? std::max(hz, kLowestHz) : kOpenHz;
    target_.store(v, std::memory_order_relaxed);
}

void VoiceFilter::Reset() {
    state_.fill({});
    active_ = false;
    mix_ = 0;
    cutoff_ = kOpenHz;
    coefsHz_ = 0;
}

void VoiceFilter::Process(float* samples, int frames) {
    if (!samples || frames <= 0 || rate_ <= 0 || channels_ <= 0) return;
    const float target = target_.load(std::memory_order_relaxed);
    const bool want = target < kOpenHz;
    if (!active_) {
        if (!want) return;  // 素通し
        // 入る: 記憶 0・周波数は上から下りる・元の音から混ぜ替える。
        Reset();
        active_ = true;
    }
    const float goal = want ? target : kOpenHz;
    const int ch = std::min(channels_, kMaxChannels);
    const float glide = dsp::FollowCoef(rate_, kGlideMs, kStep);
    const float fadeStep = 1.f / static_cast<float>(std::max(1.0, rate_ * kFadeMs * 0.001));
    for (int start = 0; start < frames; start += kStep) {
        const int n = std::min(kStep, frames - start);
        if (cutoff_ != goal) {  // 対数で近づける (聞こえ方の幅は比で決まる)
            cutoff_ = goal * std::pow(cutoff_ / goal, glide);
            if (std::abs(cutoff_ / goal - 1.f) < 1e-3f) cutoff_ = goal;
        }
        if (cutoff_ != coefsHz_) {
            coefs_ = dsp::MakeLowpass(cutoff_, kQ, rate_);
            coefsHz_ = cutoff_;
        }
        // こもらなくなるとき: 周波数がほぼ上まで戻ってから元の音へ混ぜ替える。
        const float mixGoal = want || cutoff_ < kOpenHz * 0.9f ? 1.f : 0.f;
        float* p = samples + static_cast<size_t>(start) * static_cast<size_t>(channels_);
        for (int f = 0; f < n; ++f, p += channels_) {
            if (mix_ != mixGoal) mix_ = mixGoal > mix_ ? std::min(mixGoal, mix_ + fadeStep) : std::max(mixGoal, mix_ - fadeStep);
            for (int c = 0; c < ch; ++c) {
                const float dry = p[c];
                const float wet = state_[static_cast<size_t>(c)].Process(coefs_, dry);
                p[c] = dry + (wet - dry) * mix_;
            }
        }
        if (!want && mix_ == 0) {  // 出た: 残りはもう元の音のまま
            Reset();
            return;
        }
    }
    for (int c = 0; c < ch; ++c) {
        dsp::BiquadState& s = state_[static_cast<size_t>(c)];
        if (!std::isfinite(s.z1) || !std::isfinite(s.z2)) s = {};  // (NaN が入ってきた: 記憶に残さない)
        s.Flush();
    }
}

}  // namespace rm::audio
