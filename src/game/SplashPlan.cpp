#include "game/SplashPlan.h"

#include <algorithm>
#include <utility>

namespace rm::game {

namespace {
constexpr float kLongStep = 0.25f;  // これより長い 1 回の歩みは「止まっていた」(ふつうのフレームはずっと短い)
}  // namespace

ui::Rect SplashLogoRect(const ui::Rect& area, float pixelW, float pixelH) {
    if (pixelW <= 0 || pixelH <= 0 || area.w <= 0 || area.h <= 0) return {area.x + area.w * 0.5f, area.y + area.h * 0.5f, 0, 0};
    float h = area.h * 0.25f, w = h * pixelW / pixelH;
    if (const float maxW = area.w * 0.8f; w > maxW) {
        h *= maxW / w;
        w = maxW;
    }
    return {area.x + (area.w - w) * 0.5f, area.y + (area.h - h) * 0.5f, w, h};
}

SplashClock::SplashClock(std::vector<float> seconds, float fade) : seconds_(std::move(seconds)), fade_(std::max(0.f, fade)) {
    for (float& s : seconds_) s = std::max(s, 0.1f);
}

float SplashClock::Fade() const { return Done() ? 0.f : std::min(fade_, seconds_[card_] * 0.5f); }

bool SplashClock::FullyShown() const { return !Done() && !skipping_ && t_ >= Fade(); }

float SplashClock::Alpha() const {
    if (Done()) return 0;
    if (skipping_) return std::clamp(skipFrom_ * (1 - skipT_ / kSplashSkipFade), 0.f, 1.f);
    const float f = Fade(), d = seconds_[card_];
    if (f <= 0) return 1;
    if (t_ < f) return std::clamp(t_ / f, 0.f, 1.f);
    if (t_ > d - f) return std::clamp((d - t_) / f, 0.f, 1.f);
    return 1;
}

void SplashClock::Next() {
    ++card_;
    t_ = 0;
    skipping_ = false;
    skipT_ = 0;
}

void SplashClock::Advance(double dt, bool loaded) {
    if (Done() || dt <= 0) return;
    const float step = static_cast<float>(dt);
    t_ += step;
    if (skipping_) {
        skipT_ += step;
        if (skipT_ >= kSplashSkipFade) Next();
        return;
    }
    const float d = seconds_[card_], outAt = d - Fade();
    // 1 回の長い歩み (読み込みで止まっていた・窓をドラッグした) でも、消えるところを飛ばさない: 消え始めは出しきった濃さから。
    if (step > kLongStep && t_ - step < outAt && t_ > outAt) t_ = outAt;
    // 読み込み中の最後の 1 枚: 消え始める所で待つ。
    if (!loaded && card_ + 1 == seconds_.size() && t_ >= outAt) {
        t_ = outAt;
        return;
    }
    if (t_ >= d) Next();
}

bool SplashClock::Skip(bool loaded) {
    if (Done() || skipping_ || t_ < kSplashSkipAfter) return false;
    if (!loaded && card_ + 1 == seconds_.size()) return false;
    skipFrom_ = Alpha();
    skipping_ = true;
    skipT_ = 0;
    return true;
}

}  // namespace rm::game
