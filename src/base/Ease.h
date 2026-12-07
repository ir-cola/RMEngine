#pragma once
// 速さの曲線 (イージング): 0..1 の時間の割合を、0..1 の進み具合にする。UI のトゥイーン・UI の道 (game_ui) と
// 物の Tween (docs/TWEEN.md) が同じ式を使う (憲法 2)。純粋。tests/TestGameUi.cpp と Tween のテストで見る。
//
//   const float k = rm::Eased(rm::EaseCurve::Out, elapsed / seconds);   // 0 .. 1 (Back は少し 1 を超える)
//   value = from + (to - from) * k;

#include <algorithm>
#include <cmath>

namespace rm {

// 並びは UI の速さの曲線 (game_ui の UiEase) とスクリプトの rm::UI::Ease と同じ番号。
enum class EaseCurve : int { Linear = 0, In = 1, Out = 2, InOut = 3, Bounce = 4, Back = 5 };

// t は 0..1 に収める (数でない: 1 = 終わり)。
inline float Eased(EaseCurve ease, float t) {
    t = std::clamp(std::isfinite(t) ? t : 1.f, 0.f, 1.f);
    switch (ease) {
        case EaseCurve::Linear: return t;
        case EaseCurve::In: return t * t * t;
        case EaseCurve::Out: {
            const float u = 1 - t;
            return 1 - u * u * u;
        }
        case EaseCurve::InOut: {
            if (t < 0.5f) return 4 * t * t * t;
            const float u = -2 * t + 2;
            return 1 - u * u * u / 2;
        }
        case EaseCurve::Bounce: {
            // 終わりまで落ちてそこで弾み、そのたびに小さくなる。
            constexpr float n = 7.5625f, d = 2.75f;
            if (t < 1 / d) return n * t * t;
            if (t < 2 / d) {
                t -= 1.5f / d;
                return n * t * t + 0.75f;
            }
            if (t < 2.5f / d) {
                t -= 2.25f / d;
                return n * t * t + 0.9375f;
            }
            t -= 2.625f / d;
            return n * t * t + 0.984375f;
        }
        case EaseCurve::Back: {
            // 終わりを少し通り過ぎてから戻ってくる。
            constexpr float c1 = 1.70158f, c3 = c1 + 1;
            const float u = t - 1;
            return 1 + c3 * u * u * u + c1 * u * u;
        }
    }
    return t;
}

// 番号 (スクリプトから来た int など) から。範囲の外: Out。
inline EaseCurve EaseCurveOf(int n) { return n >= 0 && n <= static_cast<int>(EaseCurve::Back) ? static_cast<EaseCurve>(n) : EaseCurve::Out; }

}  // namespace rm
