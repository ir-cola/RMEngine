#include "rm_engine/game_production/runtime/DebugDraw.h"

#include <algorithm>
#include <cmath>

namespace rm::game_production {

void DebugDraw::BeginFrame(double dt) {
    clock_ += std::max(dt, 0.0);
    std::erase_if(lines_, [&](const DebugLine& l) { return l.oneFrame || l.until < clock_; });
    std::erase_if(texts_, [&](const DebugText& t) { return t.oneFrame || t.until < clock_; });
}

bool DebugDraw::Add(DebugSpace space, Vec3 a, Vec3 b, Color color, double seconds) {
    if (lines_.size() >= kMaxLines) {
        ++dropped_;
        if (!noticeTold_) noticeDue_ = true;
        return false;
    }
    const bool oneFrame = !(seconds > 0);  // (NaN も)
    lines_.push_back({a, b, color, space, oneFrame, oneFrame ? clock_ : clock_ + seconds});
    return true;
}

bool DebugDraw::AddText(DebugSpace space, Vec3 at, std::string text, Color color, float size, double seconds) {
    if (text.empty()) return false;
    if (texts_.size() >= kMaxTexts) {
        ++dropped_;
        if (!noticeTold_) noticeDue_ = true;
        return false;
    }
    const bool oneFrame = !(seconds > 0);
    const float shown = size > 0 && std::isfinite(size) ? std::clamp(size, 1.f, 200.f) : kDefaultTextSize;
    texts_.push_back({at, std::move(text), color, shown, space, oneFrame, oneFrame ? clock_ : clock_ + seconds});
    return true;
}

bool DebugDraw::TakeOverflowNotice() {
    if (!noticeDue_) return false;
    noticeDue_ = false;
    noticeTold_ = true;
    return true;
}

void DebugDraw::Clear() {
    lines_.clear();
    texts_.clear();
    clock_ = 0;
    dropped_ = 0;
    noticeDue_ = noticeTold_ = false;
}

}  // namespace rm::game_production
