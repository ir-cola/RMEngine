#include "rm_engine/theme_explore/editor/Explore.h"

#include "editor/widgets/MovingBackdrop.h"
#include "editor/widgets/Widgets.h"
#include "rm_engine/theme_explore/editor/Scenes.h"
#include "ui/Context.h"

#include <span>

namespace rm::theme_explore {

namespace {

// 絵ごとに、ウィンドウの背景 (強さ 1) とパネル・バーの上 (弱く) の 2 つの描き方。
template <const editor::w::MovingLook& Look>
void DrawWindow(ui::Context& c, const ui::Rect&, bool floating) {
    editor::w::DrawMovingBackdrop(c, Look, floating);
}

template <const editor::w::MovingLook& Look>
void DrawSurface(ui::Context& c, const ui::Rect& r, float corner, bool floating) {
    editor::w::DrawMovingBackdropOn(c, Look, r, corner, floating, scenes::kPanelStrength);
}

// --- 火山の枠 (2026-12-15): 赤黒い太陽の表面 (scenes::kLavaFrame) ---------------------------------------------
// `r` の縁の帯 (幅 `band`) に強さ 1 で足し、その内側 `bleed` の幅には弱く足して、光が内へにじむように見せる。
// 帯は穴のあいた切り取り (Painter::PushClipExcept: 内側の四角が穴)。
constexpr float kPanelBand = 6.f, kPanelBleed = 8.f;  // パネルの縁
constexpr float kWindowBand = 8.f, kWindowBleed = 16.f;  // ウィンドウの縁

void LavaFrame(ui::Context& c, const ui::Rect& r, float corner, float band, float bleed) {
    if (r.w <= 2.f * (band + bleed) || r.h <= 2.f * (band + bleed)) return;
    auto& p = c.P();
    const ui::Rect inner = r.Inset(band);
    p.PushClipExcept(r, std::span(&inner, 1));
    editor::w::DrawMovingBackdropOn(c, scenes::kLavaFrame, r, corner, false, 1.f);
    p.PopClip();
    const ui::Rect deeper = inner.Inset(bleed);
    p.PushClipExcept(inner, std::span(&deeper, 1));
    editor::w::DrawMovingBackdropOn(c, scenes::kLavaFrame, inner, 0.f, false, 0.15f);
    p.PopClip();
}

// パネルの縁: パネルを塗った後、中身より先 (枠の上の文字はいつも読める)。
void VolcanoPanel(ui::Context& c, const ui::Rect& r, float corner) { LavaFrame(c, r, corner, kPanelBand, kPanelBleed); }

// ウィンドウ: 背景の溶岩と、フレームの終わりに一番上へウィンドウの縁 (メニューの帯・サイドバーが縁を覆っても光る)。
void VolcanoWindow(ui::Context& c, const ui::Rect&, bool floating) {
    editor::w::DrawMovingBackdrop(c, scenes::kVolcano, floating);
    c.AddOverlay([&c] { LavaFrame(c, c.Viewport(), 0.f, kWindowBand, kWindowBleed); });
}

constexpr editor::w::OrnamentInfo kSpace{"space", &DrawWindow<scenes::kSpace>, nullptr, &DrawSurface<scenes::kSpace>};
constexpr editor::w::OrnamentInfo kDeepSea{"deep_sea", &DrawWindow<scenes::kDeepSea>, nullptr, &DrawSurface<scenes::kDeepSea>};
constexpr editor::w::OrnamentInfo kVolcano{"volcano", &VolcanoWindow, &VolcanoPanel, &DrawSurface<scenes::kVolcano>};

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    for (const editor::w::OrnamentInfo* o : {&kSpace, &kDeepSea, &kVolcano}) registry.Contribute(editor::w::kOrnamentPoint, *o);
}

}  // namespace rm::theme_explore
