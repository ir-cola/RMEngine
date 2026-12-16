#pragma once
// キャンバスの表示 (拡大・ずらし・表示の反転) と、画面の点と絵の点の行き来。純粋 - tests/TestIllustPicture.cpp。
//
// 絵を描く (w::DrawCanvasPicture: PictureRect に、表示の反転はその真ん中を軸に裏返す) のと、ペンの点を絵の点に
// する (ToPicture) のは、ここの同じ式。片方だけ変えると、描いた線がペンの位置からずれる。

#include "ui/Types.h"

#include <algorithm>

namespace rm::illustration {

struct Pt {
    float x = 0, y = 0;
};

struct View {
    float zoom = 1, panX = 0, panY = 0;  // panX / panY: 絵の真ん中が、キャンバスの真ん中からどれだけずれているか (DIP)
    bool flipH = false, flipV = false;    // 表示の反転 (見た目だけ)
    bool fit = true;                      // 次に描くとき、絵を画面に合わせる
};

inline constexpr float kMinZoom = 0.02f, kMaxZoom = 64.f;

// 絵 (w x h ピクセル) が見える四角 (反転しても同じ四角。中身が裏返るだけ)。area: キャンバスの描く所。
inline ui::Rect PictureRect(const View& v, const ui::Rect& area, int w, int h) {
    const float pw = w * v.zoom, ph = h * v.zoom;
    const float cx = area.x + area.w * 0.5f + v.panX, cy = area.y + area.h * 0.5f + v.panY;
    return {cx - pw * 0.5f, cy - ph * 0.5f, pw, ph};
}

// 画面の点 (DIP) -> 絵の点 (ピクセル。ピクセル x は x..x+1)。表示の反転も戻す。
inline Pt ToPicture(const View& v, const ui::Rect& area, int w, int h, float sx, float sy) {
    const ui::Rect pr = PictureRect(v, area, w, h);
    float u = (sx - pr.x) / v.zoom, t = (sy - pr.y) / v.zoom;
    if (v.flipH) u = w - u;
    if (v.flipV) t = h - t;
    return {u, t};
}

// 絵の点 -> それが見えている画面の点 (ToPicture の逆)。
inline Pt ToScreen(const View& v, const ui::Rect& area, int w, int h, float u, float t) {
    const ui::Rect pr = PictureRect(v, area, w, h);
    if (v.flipH) u = w - u;
    if (v.flipV) t = h - t;
    return {pr.x + u * v.zoom, pr.y + t * v.zoom};
}

// `factor` 倍に。画面の (mx, my) の下に見えている絵の点は動かない (反転していても)。
inline void ZoomAt(View& v, const ui::Rect& area, int w, int h, float mx, float my, float factor) {
    const Pt keep = ToPicture(v, area, w, h, mx, my);
    v.zoom = std::clamp(v.zoom * factor, kMinZoom, kMaxZoom);
    const Pt now = ToScreen(v, area, w, h, keep.x, keep.y);
    v.panX += mx - now.x;
    v.panY += my - now.y;
}

// 絵全体が見える大きさにして真ん中に。
inline void FitView(View& v, const ui::Rect& area, int w, int h) {
    constexpr float kMargin = 24;
    if (w <= 0 || h <= 0 || area.w < 8 || area.h < 8) return;
    v.zoom = std::clamp(std::min((area.w - 2 * kMargin) / w, (area.h - 2 * kMargin) / h), kMinZoom, kMaxZoom);
    v.panX = v.panY = 0;
    v.fit = false;
}

}  // namespace rm::illustration
