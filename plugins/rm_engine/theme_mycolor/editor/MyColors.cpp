#include "rm_engine/theme_mycolor/editor/MyColors.h"

#include <algorithm>
#include <cstdint>

namespace rm::theme_mycolor {

namespace theme = editor::theme;

namespace {

// 色の表: MyColors の色と Palette の色の 1 対 1 (タイトルバーと「明るいテーマ」は別に写す)。
struct ColorPair {
    Color MyColors::*mine;
    Color theme::Palette::*palette;
};
constexpr ColorPair kPairs[] = {
    {&MyColors::bg, &theme::Palette::bg},
    {&MyColors::sidebar, &theme::Palette::sidebar},
    {&MyColors::panel, &theme::Palette::panel},
    {&MyColors::panelHeader, &theme::Palette::panelHeader},
    {&MyColors::border, &theme::Palette::border},
    {&MyColors::borderHover, &theme::Palette::borderHover},
    {&MyColors::field, &theme::Palette::field},
    {&MyColors::hover, &theme::Palette::hover},
    {&MyColors::pressed, &theme::Palette::pressed},
    {&MyColors::selected, &theme::Palette::selected},
    {&MyColors::accent, &theme::Palette::accent},
    {&MyColors::accentHover, &theme::Palette::accentHover},
    {&MyColors::accentPressed, &theme::Palette::accentPressed},
    {&MyColors::text, &theme::Palette::text},
    {&MyColors::textDim, &theme::Palette::textDim},
    {&MyColors::textFaint, &theme::Palette::textFaint},
    {&MyColors::danger, &theme::Palette::danger},
    {&MyColors::warn, &theme::Palette::warn},
    {&MyColors::folder, &theme::Palette::folder},
    {&MyColors::shadow, &theme::Palette::shadow},
    {&MyColors::scrollThumb, &theme::Palette::scrollThumb},
    {&MyColors::scrollThumbHot, &theme::Palette::scrollThumbHot},
    {&MyColors::dim, &theme::Palette::dim},
};

uint8_t Byte(float v) { return static_cast<uint8_t>(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f); }

}  // namespace

MyColors FromPalette(const theme::Palette& p) {
    MyColors c;
    for (const ColorPair& k : kPairs) c.*k.mine = p.*k.palette;
    c.caption = Color::Hex(p.caption);
    c.light = p.light;
    return c;
}

theme::Palette ToPalette(const MyColors& c) {
    theme::Palette p{};
    for (const ColorPair& k : kPairs) p.*k.palette = c.*k.mine;
    p.caption = (uint32_t{Byte(c.caption.r)} << 16) | (uint32_t{Byte(c.caption.g)} << 8) | uint32_t{Byte(c.caption.b)};
    p.light = c.light;
    return p;
}

}  // namespace rm::theme_mycolor
