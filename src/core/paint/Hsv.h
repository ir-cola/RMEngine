#pragma once
// 色の変換 (RME_PLATFORM 8 の F: 絵のソフト・色を選ぶ部品・後でマテリアルやライトも)。純粋 - tests/TestPaint.cpp。
// HSV は h: 0..1 で一周、s・v: 0..1。RGB は 0..1。

#include <algorithm>
#include <cmath>

namespace rm::paint {

struct Hsv {
    float h = 0, s = 0, v = 0;
};

inline Hsv RgbToHsv(float r, float g, float b) {
    const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
    const float d = mx - mn;
    Hsv out;
    out.v = mx;
    out.s = mx > 0 ? d / mx : 0;
    if (d > 0) {
        float h;
        if (mx == r) {
            h = (g - b) / d;
        } else if (mx == g) {
            h = 2.f + (b - r) / d;
        } else {
            h = 4.f + (r - g) / d;
        }
        h /= 6.f;
        out.h = h < 0 ? h + 1.f : h;
    }
    return out;
}

inline void HsvToRgb(Hsv c, float& r, float& g, float& b) {
    const float h = (c.h - std::floor(c.h)) * 6.f;
    const int i = static_cast<int>(h) % 6;
    const float f = h - std::floor(h);
    const float p = c.v * (1 - c.s), q = c.v * (1 - c.s * f), t = c.v * (1 - c.s * (1 - f));
    switch (i) {
        case 0: r = c.v, g = t, b = p; break;
        case 1: r = q, g = c.v, b = p; break;
        case 2: r = p, g = c.v, b = t; break;
        case 3: r = p, g = q, b = c.v; break;
        case 4: r = t, g = p, b = c.v; break;
        default: r = c.v, g = p, b = q; break;
    }
}

}  // namespace rm::paint
