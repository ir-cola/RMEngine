#pragma once
// 筆の太さを [ と ] で変えるときの次の太さ (純粋。tests/TestIllustPicture.cpp)。設計: docs/PAINT.md 4 章。
//
//   10 より小さい: 1 ずつ (整数へそろえる: 3.4 → ] で 4、[ で 3)
//   10 から上:     1.15 倍ずつ (CLIP STUDIO と同じくらいの刻み)。0.1 の桁にそろえる
// 結果は 1〜max に収める。

#include <algorithm>
#include <cmath>

namespace rm::illustration {

// 0.1 の桁にそろえる (いちばん近い方へ)。保存してある太さ・不透明度を読んだとき (前の版は細かい数が入りうる)。
inline float RoundTenth(float v) { return std::round(v * 10.f) / 10.f; }

inline float NextBrushSize(float size, bool bigger, float max) {
    constexpr float kEps = 1e-3f;  // (6.0 の 0.1 の誤差で 7 を飛ばさない)
    float s;
    if (bigger ? size < 10.f - kEps : size <= 10.f + kEps) {
        s = bigger ? std::floor(size + kEps) + 1.f : std::ceil(size - kEps) - 1.f;
    } else {
        s = std::round((bigger ? size * 1.15f : size / 1.15f) * 10.f) / 10.f;
        if (!bigger && s < 10.f) s = 10.f;  // (10 より上から下りるときは 10 で 1 回止まる)
    }
    return std::clamp(s, 1.f, max);
}

}  // namespace rm::illustration
