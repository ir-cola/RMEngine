#include "core/paint/PaperGrain.h"

#include <algorithm>
#include <cmath>

namespace rm::paint {

float CellHash(int x, int y) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h >> 8) / static_cast<float>(1u << 24);
}

namespace {

// 値のノイズ (格子の点の数を、なめらかにつなぐ)。
float ValueNoise(float x, float y) {
    const float fx0 = std::floor(x), fy0 = std::floor(y);
    const int xi = static_cast<int>(fx0), yi = static_cast<int>(fy0);
    const float fx = x - fx0, fy = y - fy0;
    const float sx = fx * fx * (3.f - 2.f * fx), sy = fy * fy * (3.f - 2.f * fy);
    const float a = CellHash(xi, yi), b = CellHash(xi + 1, yi), c = CellHash(xi, yi + 1), d = CellHash(xi + 1, yi + 1);
    return a + (b - a) * sx + (c - a) * sy + (a - b - c + d) * sx * sy;
}

// 一番近い粒の中心までの距離 (セルのノイズ。cell: 粒の間隔)。
float CellDistance(float x, float y, float cell) {
    const int cx = static_cast<int>(std::floor(x / cell)), cy = static_cast<int>(std::floor(y / cell));
    float best = 1e9f;
    for (int j = -1; j <= 1; ++j) {
        for (int i = -1; i <= 1; ++i) {
            const float px = (static_cast<float>(cx + i) + CellHash(cx + i, cy + j)) * cell;
            const float py = (static_cast<float>(cy + j) + CellHash(cy + j + 7919, cx + i)) * cell;
            best = std::min(best, std::hypot(x - px, y - py));
        }
    }
    return best;
}

}  // namespace

float GrainAt(GrainKind kind, float x, float y, float scale) {
    const float s = std::clamp(scale, 0.05f, 20.f);
    x /= s;
    y /= s;
    float g = 1.f;
    switch (kind) {
        case GrainKind::None:
            return 1.f;
        case GrainKind::Drawing:
            g = 0.55f * ValueNoise(x / 1.5f, y / 1.5f) + 0.45f * ValueNoise(x / 4.f, y / 4.f);
            break;
        case GrainKind::Canvas: {
            // 縦糸と横糸 (互い違いに上下する織り目) + 糸のむら。
            const float w = std::sin(x * 0.9f) * std::sin(y * 0.9f);
            g = 0.5f + 0.35f * (w >= 0 ? std::sqrt(w) : -std::sqrt(-w)) + 0.15f * (ValueNoise(x / 2.f, y / 2.f) - 0.5f);
            break;
        }
        case GrainKind::Watercolor:
            g = std::min(1.f, CellDistance(x, y, 7.f) / 6.f) * 0.7f + 0.3f * ValueNoise(x / 2.f, y / 2.f);
            break;
        case GrainKind::Rough:
            g = 0.6f * ValueNoise(x / 3.f, y / 3.f) + 0.4f * ValueNoise(x / 8.f, y / 8.f);
            break;
    }
    return std::clamp(g, 0.f, 1.f);
}

float GrainCoverage(float c, float g, float amount) {
    c = std::clamp(c, 0.f, 1.f);
    amount = std::clamp(amount, 0.f, 1.f);
    if (amount <= 0.f || c <= 0.f) return c;
    const float through = std::clamp((std::clamp(g, 0.f, 1.f) + c - 1.f) * 4.f, 0.f, 1.f);
    return c * (1.f - amount + amount * through);
}

}  // namespace rm::paint
