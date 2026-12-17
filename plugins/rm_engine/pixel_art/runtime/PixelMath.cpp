#include "rm_engine/pixel_art/runtime/PixelMath.h"

#include <algorithm>
#include <cmath>

namespace rm::pixel_art {

Placement PlaceScaled(int lowW, int lowH, const Area& area, float pixelsPerDip, bool integer) {
    Placement p;
    if (lowW <= 0 || lowH <= 0 || area.w <= 0 || area.h <= 0) return p;
    const float ppd = pixelsPerDip > 0 ? pixelsPerDip : 1.f;
    const float aw = area.w * ppd, ah = area.h * ppd;  // (本当のピクセル)
    float w = 0, h = 0;
    if (integer) {
        const int k = static_cast<int>(std::floor(std::min(aw / static_cast<float>(lowW), ah / static_cast<float>(lowH)) + 1e-4f));
        if (k >= 1) {
            p.scale = k;
            w = static_cast<float>(lowW * k), h = static_cast<float>(lowH * k);
        } else {
            const int n = static_cast<int>(std::ceil(std::max(static_cast<float>(lowW) / aw, static_cast<float>(lowH) / ah) - 1e-4f));
            p.scale = -std::max(n, 1);
            w = std::max(1.f, std::floor(static_cast<float>(lowW) / static_cast<float>(-p.scale)));
            h = std::max(1.f, std::floor(static_cast<float>(lowH) / static_cast<float>(-p.scale)));
        }
    } else {
        const float s = std::min(aw / static_cast<float>(lowW), ah / static_cast<float>(lowH));
        w = std::max(1.f, std::round(static_cast<float>(lowW) * s)), h = std::max(1.f, std::round(static_cast<float>(lowH) * s));
    }
    const float x = std::round(area.x * ppd + (aw - w) * 0.5f), y = std::round(area.y * ppd + (ah - h) * 0.5f);
    p.dest = {x / ppd, y / ppd, w / ppd, h / ppd};
    return p;
}

int PartPixels(int full, float part, float whole) {
    if (full <= 0) return 1;
    const float f = whole > 0 && part > 0 ? part / whole : 1.f;
    return std::clamp(static_cast<int>(std::lround(static_cast<double>(full) * f)), 1, kMaxPixels);
}

float UniformTexels(float t) {
    if (!(t > 0) || !std::isfinite(t)) return 1.f;
    if (t >= 1.f) return std::max(1.f, std::round(t));
    return 1.f / std::max(1.f, std::round(1.f / t));
}

float SnapCenter(float center, float step, int pixels) {
    if (!(step > 0)) return center;
    const float o = (pixels % 2 != 0) ? step * 0.5f : 0.f;
    return std::round((center - o) / step) * step + o;
}

float SnapOffset(float corner, float step) {
    if (!(step > 0)) return 0;
    return std::round(corner / step) * step - corner;
}

}  // namespace rm::pixel_art
