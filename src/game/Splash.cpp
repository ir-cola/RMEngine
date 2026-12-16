#include "game/Splash.h"

#include <algorithm>

namespace rm::game {

void DrawSplash(ui::Painter& p, const ui::Rect& area, Color background, ID2D1Bitmap* image, bool tint, float alpha) {
    p.FillRect(area, background.Alpha(1));
    alpha = std::clamp(alpha, 0.f, 1.f);
    if (!image || alpha <= 0) return;
    const D2D1_SIZE_U px = image->GetPixelSize();
    const ui::Rect dst = SplashLogoRect(area, static_cast<float>(px.width), static_cast<float>(px.height));
    if (tint) {
        p.ImageTinted(image, dst, InkOn(background).Alpha(alpha));
    } else {
        p.Image(image, dst, alpha);
    }
}

}  // namespace rm::game
