#include "rm_engine/game_production/runtime/DebugTextDraw.h"

#include "base/Utf.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace rm::game_production {

namespace {

constexpr Color kShadow{0, 0, 0, 0.85f};

}  // namespace

void DrawDebugTexts(ui::Painter& p, std::span<const DebugText> texts, DebugSpace space, const DebugTextPlace& place, float scale) {
    for (const DebugText& t : texts) {
        if (t.space != space || !(t.color.a > 0)) continue;
        const std::optional<Vec2> at = place(t.at);
        if (!at || !std::isfinite(at->x) || !std::isfinite(at->y)) continue;
        const std::wstring text = Utf8ToWide(t.text);
        const float size = std::max(1.f, t.size * scale);
        const float w = p.TextWidth(text, size) + 2, h = std::ceil(size * 1.4f);
        const ui::Rect r = space == DebugSpace::Screen ? ui::Rect{at->x, at->y, w, h} : ui::Rect{at->x - w * 0.5f, at->y - h, w, h};
        ui::TextStyle style;
        style.size = size;
        style.ellipsis = false;
        style.color = {kShadow.r, kShadow.g, kShadow.b, kShadow.a * t.color.a};
        const float off = std::max(1.f, size / 14.f);
        p.Text({r.x + off, r.y + off, r.w, r.h}, text, style);
        style.color = t.color;
        p.Text(r, text, style);
    }
}

void DebugTextPainter::Draw(platform::Gfx& gfx, ID2D1DeviceContext* dc, std::span<const DebugText> texts, DebugSpace space,
                            const DebugTextPlace& place, float scale) {
    if (!dc || std::none_of(texts.begin(), texts.end(), [&](const DebugText& t) { return t.space == space; })) return;
    if (!ready_) {
        painter_.Init(gfx.DWrite());
        ready_ = true;
        generation_ = gfx.Generation();
    } else if (generation_ != gfx.Generation()) {
        painter_.DeviceChanged();
        generation_ = gfx.Generation();
    }
    painter_.Begin(dc);
    DrawDebugTexts(painter_, texts, space, place, scale);
    painter_.End();
}

namespace {

class ScreenTexts final : public ScreenDrawer {
public:
    void Draw(const ScreenDrawFrame& f) override {
        if (!f.playing || !f.debug || !f.dc || !(f.screen.x > 0) || !(f.screen.y > 0) || !(f.width > 0) || !(f.height > 0)) return;
        // ゲームの画面の DIP → dc の所 (エディターのゲームビューは縮めて見せる)。文字も同じだけ縮む。
        const float sx = f.width / f.screen.x, sy = f.height / f.screen.y;
        painter_.Draw(f.gfx, f.dc, f.debug->Texts(), DebugSpace::Screen, [&](Vec3 p) { return std::optional<Vec2>(Vec2{f.x + p.x * sx, f.y + p.y * sy}); },
                      std::min(sx, sy));
    }

private:
    DebugTextPainter painter_;
};

std::unique_ptr<ScreenDrawer> CreateScreenTexts() { return std::make_unique<ScreenTexts>(); }

}  // namespace

const ScreenDrawInfo& DebugTextScreenDraw() {
    // (ゲーム UI (0) とシーンの切り替えの上、デバッグコンソール (1000) の下)
    static const ScreenDrawInfo kDraw{900, &CreateScreenTexts};
    return kDraw;
}

}  // namespace rm::game_production
