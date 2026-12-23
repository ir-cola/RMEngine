#include "rm_engine/achievements/runtime/Notice.h"

#include <algorithm>
#include <cmath>

namespace rm::achievements {

namespace {

float EaseOut(float t) {
    t = std::clamp(t, 0.f, 1.f);
    return 1 - (1 - t) * (1 - t) * (1 - t);
}

}  // namespace

NoticePlace PlaceNotice(NoticeCorner corner, Vec2 screen, float age, float seconds) {
    NoticePlace p;
    if (!(screen.x > 0) || !(screen.y > 0) || !(seconds > 0) || age < 0 || age >= seconds) return p;
    p.h = screen.y * kNoticeHeightRatio;
    p.w = std::min(p.h * kNoticeWidthRatio, screen.x * 0.9f);
    const float margin = screen.y * kNoticeMarginRatio;
    // 出ている割合 (0: 外・1: 決まった所): 始めにすべって出て、終わりにすべって消える。
    const float slide = std::min(kNoticeSlide, seconds * 0.5f);
    const float in = slide > 0 ? EaseOut(age / slide) : 1.f;
    const float out = slide > 0 ? EaseOut((seconds - age) / slide) : 1.f;
    const float shown = std::min(in, out);
    p.alpha = shown;
    p.visible = shown > 0;
    const bool right = corner == NoticeCorner::BottomRight || corner == NoticeCorner::TopRight;
    const bool top = corner == NoticeCorner::TopRight || corner == NoticeCorner::TopLeft || corner == NoticeCorner::TopCenter;
    p.y = top ? margin : screen.y - margin - p.h;
    if (corner == NoticeCorner::TopCenter) {
        // 上から下りてくる。
        p.x = (screen.x - p.w) * 0.5f;
        p.y = margin - (1 - shown) * (p.h + margin);
        return p;
    }
    // 横から入ってくる。
    const float home = right ? screen.x - margin - p.w : margin;
    const float away = right ? screen.x : -p.w;
    p.x = away + (home - away) * shown;
    return p;
}

}  // namespace rm::achievements
