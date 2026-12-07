#include "rm_engine/tween/runtime/TweenMath.h"

#include <algorithm>
#include <cmath>

namespace rm::tween {

namespace {

double NonNegative(double v) { return std::isfinite(v) && v > 0 ? v : 0; }

}  // namespace

TweenSample SampleTween(const TweenTiming& timing, double t) {
    TweenSample s;
    const double delay = NonNegative(timing.delay);
    if (!std::isfinite(t) || t < delay) return s;  // まだ待っている
    s.started = true;
    const double seconds = NonNegative(timing.seconds);
    const bool pingPong = timing.loop == TweenLoop::PingPong;
    if (seconds <= 0) {
        // 0 秒: 頼んだその場で終わり (繰り返しても同じ所なので、ずっと繰り返さない)。
        s.finished = true;
        s.amount = pingPong ? 0.f : 1.f;
        return s;
    }
    const double legs = (t - delay) / seconds;  // 何回分 (往復は片道の数) 進んだか
    const double count = timing.count > 0 ? timing.count : 0;
    switch (timing.loop) {
        case TweenLoop::Once:
            if (legs >= 1) {
                s.finished = true;
                s.amount = 1;
            } else {
                s.amount = Eased(timing.ease, static_cast<float>(legs));
            }
            break;
        case TweenLoop::Repeat:
            if (count > 0 && legs >= count) {
                s.finished = true;
                s.amount = 1;
            } else {
                s.amount = Eased(timing.ease, static_cast<float>(legs - std::floor(legs)));
            }
            break;
        case TweenLoop::PingPong:
            if (count > 0 && legs >= 2 * count) {
                s.finished = true;
                s.amount = 0;
            } else {
                const double leg = std::floor(legs);
                const float f = static_cast<float>(legs - leg);
                // 帰りは同じ曲線を逆から (行きの映像を逆に流したもの)。
                s.amount = std::fmod(leg, 2.0) < 1 ? Eased(timing.ease, f) : Eased(timing.ease, 1 - f);
            }
            break;
    }
    return s;
}

TweenValue TweenGoal(const TweenValue& from, const TweenValue& value, unsigned mask, bool relative) {
    TweenValue to = from;
    for (int i = 0; i < 4; ++i) {
        if ((mask & (1u << i)) == 0) continue;
        to.v[i] = relative ? from.v[i] + value.v[i] : value.v[i];
    }
    return to;
}

TweenValue TweenMix(const TweenValue& from, const TweenValue& to, float amount) {
    TweenValue out;
    for (int i = 0; i < 4; ++i) out.v[i] = from.v[i] + (to.v[i] - from.v[i]) * amount;
    return out;
}

}  // namespace rm::tween
