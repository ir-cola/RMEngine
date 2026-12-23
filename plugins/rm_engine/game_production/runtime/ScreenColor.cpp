#include "rm_engine/game_production/runtime/ScreenColor.h"

#include <algorithm>
#include <cmath>

namespace rm::game_production {

namespace {

constexpr ColorMatrix3 kIdentity{};
// Machado, Oliveira, Fernandes (2009) の重さ 1.0 の行列 (線形の RGB)。
constexpr ColorMatrix3 kProtan{{0.152286f, 1.052583f, -0.204868f, 0.114503f, 0.786281f, 0.099216f, -0.003882f, -0.048116f, 1.051998f}};
constexpr ColorMatrix3 kDeutan{{0.367322f, 0.860646f, -0.227968f, 0.280085f, 0.672501f, 0.047413f, -0.011820f, 0.042940f, 0.968881f}};
constexpr ColorMatrix3 kTritan{{1.255528f, -0.076749f, -0.178779f, -0.078411f, 0.930809f, 0.147602f, 0.004733f, 0.691367f, 0.303900f}};
// 失われた差を移す先 (Fidaner ほか): 赤緑が見分けにくい (P・D) → 緑と青へ。青黄が見分けにくい (T) → 赤と緑へ。
constexpr ColorMatrix3 kShiftRedGreen{{0, 0, 0, 0.7f, 1, 0, 0.7f, 0, 1}};
constexpr ColorMatrix3 kShiftBlueYellow{{1, 0, 0.7f, 0, 1, 0.7f, 0, 0, 0}};

float Unit(float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 0.f; }

// a + (b - a) t
ColorMatrix3 Mix(const ColorMatrix3& a, const ColorMatrix3& b, float t) {
    ColorMatrix3 r;
    for (int i = 0; i < 9; ++i) r.m[i] = a.m[i] + (b.m[i] - a.m[i]) * t;
    return r;
}

ColorMatrix3 g_screen{};
ColorVision g_preview = ColorVision::None;
float g_flashScale = 1;

}  // namespace

ColorMatrix3 Multiply(const ColorMatrix3& a, const ColorMatrix3& b) {
    ColorMatrix3 r;
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            float v = 0;
            for (int k = 0; k < 3; ++k) v += a.m[row * 3 + k] * b.m[k * 3 + col];
            r.m[row * 3 + col] = v;
        }
    }
    return r;
}

Color Apply(const ColorMatrix3& m, Color c) {
    return {m.m[0] * c.r + m.m[1] * c.g + m.m[2] * c.b, m.m[3] * c.r + m.m[4] * c.g + m.m[5] * c.b, m.m[6] * c.r + m.m[7] * c.g + m.m[8] * c.b, c.a};
}

bool IsIdentity(const ColorMatrix3& m, float eps) {
    for (int i = 0; i < 9; ++i) {
        if (!(std::fabs(m.m[i] - kIdentity.m[i]) <= eps)) return false;
    }
    return true;
}

ColorMatrix3 SimulateVision(ColorVision vision, float severity) {
    switch (vision) {
    case ColorVision::Protan: return Mix(kIdentity, kProtan, Unit(severity));
    case ColorVision::Deutan: return Mix(kIdentity, kDeutan, Unit(severity));
    case ColorVision::Tritan: return Mix(kIdentity, kTritan, Unit(severity));
    case ColorVision::None: break;
    }
    return kIdentity;
}

ColorMatrix3 CorrectVision(ColorVision vision, float strength) {
    if (vision == ColorVision::None) return kIdentity;
    const ColorMatrix3 sim = SimulateVision(vision, 1);
    ColorMatrix3 lost;  // I - S
    for (int i = 0; i < 9; ++i) lost.m[i] = kIdentity.m[i] - sim.m[i];
    const ColorMatrix3 moved = Multiply(vision == ColorVision::Tritan ? kShiftBlueYellow : kShiftRedGreen, lost);
    ColorMatrix3 full;
    for (int i = 0; i < 9; ++i) full.m[i] = kIdentity.m[i] + moved.m[i];
    return Mix(kIdentity, full, Unit(strength));
}

ColorMatrix3 FinishMatrix(const ColorMatrix3& correction, ColorVision preview) {
    return preview == ColorVision::None ? correction : Multiply(SimulateVision(preview, 1), correction);
}

void SetScreenColor(const ColorMatrix3& m) { g_screen = m; }
const ColorMatrix3& ScreenColor() { return g_screen; }
void SetVisionPreview(ColorVision vision) { g_preview = vision; }
ColorVision VisionPreview() { return g_preview; }
void SetFlashScale(float scale) { g_flashScale = std::isfinite(scale) ? std::clamp(scale, 0.f, 1.f) : 1.f; }
float FlashScale() { return g_flashScale; }

void ResetScreenFinish() {
    g_screen = kIdentity;
    g_flashScale = 1;
}

void StartFlash(ScreenFlash& f, Color color, float strength, float seconds, double now) {
    if (!(seconds > 0) || !std::isfinite(seconds)) {
        f = {};
        return;
    }
    f.color = color;
    f.strength = Unit(strength);
    f.seconds = std::min(seconds, 60.f);
    f.start = now;
}

Color FlashColor(const ScreenFlash& f, double now, float scale) {
    Color c = f.color;
    const double age = now - f.start;
    if (!(f.seconds > 0) || !(age >= 0) || age >= f.seconds) {
        c.a = 0;
        return c;
    }
    const float left = 1.f - static_cast<float>(age / f.seconds);
    c.a = Unit(f.color.a) * f.strength * left * (std::isfinite(scale) ? std::clamp(scale, 0.f, 1.f) : 1.f);
    return c;
}

}  // namespace rm::game_production
