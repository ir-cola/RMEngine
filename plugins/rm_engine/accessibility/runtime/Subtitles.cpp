#include "rm_engine/accessibility/runtime/Subtitles.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace rm::accessibility {

void SubtitleQueue::Show(std::string text, std::string speaker, float seconds) {
    if (text.empty()) return;
    if (!(seconds > 0) || !std::isfinite(seconds)) seconds = kSubtitleSeconds;
    if (!lines_.empty() && lines_.back().text == text && lines_.back().speaker == speaker) {
        lines_.back().left = std::max(lines_.back().left, seconds);
        return;
    }
    lines_.push_back({std::move(text), std::move(speaker), seconds});
    SetMaxLines(maxLines_);
}

void SubtitleQueue::Step(float dt) {
    if (!(dt > 0) || !std::isfinite(dt)) return;
    for (Subtitle& s : lines_) s.left -= dt;
    std::erase_if(lines_, [](const Subtitle& s) { return s.left <= 0; });
}

void SubtitleQueue::SetMaxLines(int lines) {
    maxLines_ = std::max(lines, 1);
    if (lines_.size() > static_cast<size_t>(maxLines_)) lines_.erase(lines_.begin(), lines_.end() - maxLines_);
}

std::string SubtitleText(const Subtitle& s, bool speaker) {
    if (!speaker || s.speaker.empty()) return s.text;
    return s.speaker + ": " + s.text;
}

float SubtitleAlpha(const Subtitle& s) { return std::clamp(s.left / kSubtitleFade, 0.f, 1.f); }

float SubtitleTextSize(float screenHeight, float sizeScale) {
    const float k = std::isfinite(sizeScale) ? std::clamp(sizeScale, 0.5f, 2.f) : 1.f;
    return std::max(screenHeight, 1.f) * kSubtitleTextShare * k;
}

SoundSide SoundSideOf(Vec3 ear, Vec3 forward, Vec3 up, Vec3 at, bool flat) {
    const Vec3 d{at.x - ear.x, at.y - ear.y, at.z - ear.z};
    if (flat) {
        if (!(std::fabs(d.x) >= kSoundCenter)) return SoundSide::None;
        return d.x < 0 ? SoundSide::Left : SoundSide::Right;
    }
    // 右 = 上 × 前 (このエンジンは左手系: 上 (0,1,0) × 前 (0,0,1) = 右 (1,0,0))。
    const Vec3 right{up.y * forward.z - up.z * forward.y, up.z * forward.x - up.x * forward.z, up.x * forward.y - up.y * forward.x};
    auto dot = [](Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    auto length = [&](Vec3 a) { return std::sqrt(dot(a, a)); };
    const float rl = length(right), fl = length(forward);
    if (!(rl > 1e-6f) || !(fl > 1e-6f)) return SoundSide::None;
    const float r = dot(d, right) / rl, f = dot(d, forward) / fl;
    if (!(std::sqrt(r * r + f * f) >= kSoundCenter)) return SoundSide::None;  // (真上・真下・すぐそば)
    if (std::fabs(r) >= std::fabs(f)) return r < 0 ? SoundSide::Left : SoundSide::Right;
    return f < 0 ? SoundSide::Back : SoundSide::Front;
}

std::string SoundCaption(std::string_view caption, SoundSide side) {
    if (caption.empty()) return {};
    const std::string inner = "[" + std::string(caption) + "]";
    switch (side) {
    case SoundSide::Left: return "← " + inner;
    case SoundSide::Right: return inner + " →";
    case SoundSide::Front: return "↑ " + inner;
    case SoundSide::Back: return "↓ " + inner;
    case SoundSide::None: break;
    }
    return inner;
}

}  // namespace rm::accessibility
