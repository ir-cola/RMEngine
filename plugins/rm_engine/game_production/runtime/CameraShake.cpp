#include "rm_engine/game_production/runtime/CameraShake.h"

#include <algorithm>
#include <cmath>

namespace rm::game_production {

namespace {

bool Positive(float v) { return v > 0 && std::isfinite(v); }

// -1 .. 1 のなめらかな揺れ: 周りの速さの違う 3 つの波 (割り切れない比なので、すぐには同じ形に戻らない)。
// `phase` で軸ごとに形を変える。
float Wave(float t, float phase) {
    constexpr float kTau = 6.2831853f;
    return 0.5f * std::sin(kTau * (13.0f * t + phase)) + 0.3f * std::sin(kTau * (21.7f * t + 2.3f * phase + 0.4f)) +
           0.2f * std::sin(kTau * (34.1f * t + 3.7f * phase + 0.8f));
}

}  // namespace

float ShakeAmount(const CameraShake& s) {
    if (!(s.left > 0) || !(s.seconds > 0)) return 0;
    return s.strength * std::clamp(s.left / s.seconds, 0.f, 1.f);
}

bool StartShake(CameraShake& s, float strength, float seconds) {
    if (!Positive(strength) || !Positive(seconds)) return false;
    strength = std::min(strength, kShakeMaxStrength);
    seconds = std::min(seconds, kShakeMaxSeconds);
    if (strength < ShakeAmount(s)) return false;  // (今の揺れの方が強い: そのまま)
    const float clock = s.left > 0 ? s.clock : 0;  // (揺れている間は形を続ける: 置き換えてもぴくっとしない)
    s = {strength, seconds, seconds, clock};
    return true;
}

void StopShake(CameraShake& s) { s = {}; }

void AdvanceShake(CameraShake& s, float dt) {
    if (!(s.left > 0)) return;
    if (!(dt > 0) || !std::isfinite(dt)) return;
    s.left = std::max(0.f, s.left - dt);
    s.clock += dt;
    if (s.left == 0) s = {};
}

ShakeOffset ShakeOffsetOf(const CameraShake& s) {
    const float a = ShakeAmount(s);
    if (!(a > 0)) return {};
    const float t = s.clock;
    const float turn = std::min(a * kShakeTurnDegreesPerUnit, kShakeMaxTurnDegrees);
    // (Wave の和は -1 .. 1 に収まる: 0.5 + 0.3 + 0.2)
    const ShakeOffset o{{a * Wave(t, 0.00f), a * Wave(t, 0.31f), a * Wave(t, 0.67f)}, {turn * Wave(t, 0.13f), turn * Wave(t, 0.49f), turn * Wave(t, 0.83f)}};
    return ScaleShake(o, ShakeScale());
}

namespace {
float g_shakeScale = 1;  // (遊ぶ人の設定。ゲーム 1 つの間: アクセシビリティのサービスが書いて、終わりに 1 へ戻す)
float Clamp01(float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 1.f; }
}  // namespace

void SetShakeScale(float scale) { g_shakeScale = Clamp01(scale); }
float ShakeScale() { return g_shakeScale; }

ShakeOffset ScaleShake(const ShakeOffset& o, float scale) {
    const float k = Clamp01(scale);
    return {{o.move.x * k, o.move.y * k, o.move.z * k}, {o.turnDegrees.x * k, o.turnDegrees.y * k, o.turnDegrees.z * k}};
}

}  // namespace rm::game_production
