#include "core/paint/Adjust.h"

#include "core/paint/Hsv.h"

#include <algorithm>
#include <cmath>

namespace rm::paint {

namespace {

uint8_t Byte(float v01) { return static_cast<uint8_t>(std::clamp(v01, 0.f, 1.f) * 255.f + 0.5f); }

// 0..1 の量を k (-1..1) の向きへ: +1 で 1、-1 で 0。
float Push(float x, float k) { return k >= 0 ? x + (1.f - x) * k : x * (1.f + k); }

}  // namespace

Rgba8 ShiftHsv(Rgba8 p, const HsvShift& s) {
    Hsv h = RgbToHsv(p.r / 255.f, p.g / 255.f, p.b / 255.f);
    h.h += s.hue / 360.f;
    h.s = std::clamp(Push(h.s, std::clamp(s.saturation, -100.f, 100.f) / 100.f), 0.f, 1.f);
    h.v = std::clamp(Push(h.v, std::clamp(s.value, -100.f, 100.f) / 100.f), 0.f, 1.f);
    float r = 0, g = 0, b = 0;
    HsvToRgb(h, r, g, b);
    return {Byte(r), Byte(g), Byte(b), p.a};
}

Rgba8 BrightnessContrast(Rgba8 p, float brightness, float contrast) {
    const float add = std::clamp(brightness, -100.f, 100.f) / 100.f;
    const float c = std::clamp(contrast, -100.f, 100.f) / 100.f;
    const float f = c >= 0 ? 1.f / std::max(1.f - c, 0.01f) : 1.f + c;  // (+100: ほぼ 2 値 / -100: 灰色)
    auto one = [&](uint8_t v) { return Byte((v / 255.f + add - 0.5f) * f + 0.5f); };
    return {one(p.r), one(p.g), one(p.b), p.a};
}

Rgba8 InvertRgb(Rgba8 p) { return {static_cast<uint8_t>(255 - p.r), static_cast<uint8_t>(255 - p.g), static_cast<uint8_t>(255 - p.b), p.a}; }

Rgba8 Recolor(Rgba8 p, Rgba8 color) { return {color.r, color.g, color.b, p.a}; }

void AdjustColors(const Raster& before, Raster& out, const std::vector<uint8_t>* clip, IRect r, const std::function<Rgba8(Rgba8)>& fn) {
    if (before.Width() != out.Width() || before.Height() != out.Height()) return;
    const int w = before.Width();
    if (clip && clip->size() != static_cast<size_t>(w) * before.Height()) clip = nullptr;
    r = r.Intersect(before.Bounds());
    for (int y = r.y0; y < r.y1; ++y) {
        for (int x = r.x0; x < r.x1; ++x) {
            const Rgba8 b = before.At(x, y);
            if (!b.a) {
                out.Set(x, y, b);
                continue;
            }
            const int m = clip ? (*clip)[static_cast<size_t>(y) * w + x] : 255;
            if (!m) {
                out.Set(x, y, b);
                continue;
            }
            const Rgba8 a = fn(b);
            auto mix = [m](uint8_t u, uint8_t v) { return static_cast<uint8_t>((u * (255 - m) + v * m + 127) / 255); };
            out.Set(x, y, {mix(b.r, a.r), mix(b.g, a.g), mix(b.b, a.b), b.a});
        }
    }
}

}  // namespace rm::paint
