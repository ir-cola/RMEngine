#include "editor/widgets/Widgets.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "core/paint/Hsv.h"
#include "editor/lang/Lang.h"
#include "editor/widgets/FolderWindow.h"
#include "editor/widgets/IconAtlas.h"
#include "editor/widgets/PickTree.h"
#include "editor/widgets/Theme.h"
#include "platform/Gfx.h"
#include "platform/Image.h"
#include "resource.h"
#include "ui/Path.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <map>
#include <unordered_map>

namespace rm::editor::w {

using ui::Color;
using ui::Rect;

// ---------------------------------------------------------------------------
// 面・アイコン・行・タブ: それぞれの描き方は 1 本だけ
// ---------------------------------------------------------------------------

namespace {

void FillGradient(ui::Painter& p, const Rect& r, float radius, const theme::Gradient& g) { p.FillRoundRectGradient(r, radius, g.top, g.bottom); }

// 盛り上がった面の上の縁に当たる光。
void TopLight(ui::Painter& p, const Rect& r, float radius, Color c) {
    const float inset = std::max(radius, 2.f);
    if (r.w > inset * 2) p.FillRect({r.x + inset, r.y + 1, r.w - inset * 2, 1}, c);
}

}  // namespace

void DrawSurface(ui::Context& c, const Rect& r, Surface s, float radius) {
    if (r.w <= 0 || r.h <= 0) return;
    auto& p = c.P();
    switch (s) {
        case Surface::Panel:
            DrawPanelFrame(c, r, ui::Corners::All(radius));
            break;
        case Surface::Raised:
            FillGradient(p, r, radius, theme::Raised(theme::PanelHeader));
            TopLight(p, r, radius, theme::Highlight());
            p.StrokeRoundRect(r, radius, theme::Border);
            break;
        case Surface::Hovered:
            FillGradient(p, r, radius, theme::Raised(theme::Hover));
            TopLight(p, r, radius, theme::Highlight());
            if (!DrawThemeGlow(c, r, radius)) p.StrokeRoundRect(r, radius, theme::BorderHover);
            break;
        case Surface::Pressed:
            FillGradient(p, r, radius, theme::Raised(theme::Pressed).Flipped());
            if (!DrawThemeGlow(c, r, radius)) p.StrokeRoundRect(r, radius, theme::Border);
            break;
        case Surface::Sunken:
            FillGradient(p, r, radius, theme::Sunken(theme::Field));
            p.StrokeRoundRect(r, radius, theme::Border);
            break;
        case Surface::Accent:
        case Surface::AccentHovered:
        case Surface::AccentPressed: {
            const Color base = s == Surface::Accent ? theme::Accent : s == Surface::AccentHovered ? theme::AccentHover : theme::AccentPressed;
            const theme::Gradient g = theme::AccentOf(base);
            FillGradient(p, r, radius, s == Surface::AccentPressed ? g.Flipped() : g);
            if (s != Surface::AccentPressed) TopLight(p, r, radius, theme::AccentHighlight());
            if (s == Surface::Accent || !DrawThemeGlow(c, r, radius)) p.StrokeRoundRect(r, radius, theme::AccentPressed);
            break;
        }
        case Surface::Selected:
            FillGradient(p, r, radius, theme::Raised(theme::Selected));
            TopLight(p, r, radius, theme::Highlight());
            if (!DrawThemeGlow(c, r, radius)) p.StrokeRoundRect(r, radius, theme::Accent.Alpha(0.35f));
            break;
        case Surface::Popup:
            p.Shadow(r, radius, theme::Shadow, 14);
            FillGradient(p, r, radius, theme::Raised(theme::PanelHeader));
            TopLight(p, r, radius, theme::Highlight());
            p.StrokeRoundRect(r, radius, theme::Border);
            break;
    }
}

namespace {

// どのウィンドウが独立したパネルのウィンドウか (DrawBackdrop が控える。その絵は明るめ)。
std::unordered_map<const ui::Context*, bool>& FloatingWindows() {
    static std::unordered_map<const ui::Context*, bool> floating;
    return floating;
}

// ウィンドウごとの、ボタンの場所 (KeepOrnamentOff): 今のフレームで集めているものと、前のフレームのもの。
struct ButtonSpots {
    std::vector<Rect> now, last;
};
std::unordered_map<const ui::Context*, ButtonSpots>& Spots() {
    static std::unordered_map<const ui::Context*, ButtonSpots> spots;
    return spots;
}

}  // namespace

void DrawBackdrop(ui::Context& c, bool floating) {
    FloatingWindows()[&c] = floating;
    ButtonSpots& spots = Spots()[&c];  // (フレームの始め: 前のフレームのボタンの場所を使う)
    spots.last = std::move(spots.now);
    spots.now.clear();
    if (const OrnamentInfo* o = theme::CurrentOrnament) {
        c.P().PushClipExcept(c.Viewport(), spots.last);
        o->window(c, c.Viewport(), floating);
        c.P().PopClip();
    }
}

bool DrawThemeGlow(ui::Context& c, const Rect& r, float corner) {
    const OrnamentInfo* o = theme::CurrentOrnament;
    if (!o || !o->glow || r.w <= 0 || r.h <= 0) return false;
    o->glow(c, r, corner);
    return true;
}

void PlateText(ui::Context& c, const Rect& r, std::wstring_view text, const ui::TextStyle& ts) {
    auto& p = c.P();
    if (theme::CurrentOrnament && !text.empty() && r.w > 0 && r.h > 0) {
        // 文字の占める所 (欄の中の揃え方のとおり)。折り返す・改行のある文字は欄の幅いっぱい。
        const bool lines = ts.wrap || text.find(L'\n') != std::wstring_view::npos;
        const float tw = lines ? r.w : std::min(r.w, p.TextWidth(text, ts.size, ts.bold));
        const float th = std::min(r.h, p.TextHeight(text, ts.size, ts.wrap ? r.w : 100000.f, ts.bold));
        const float x = ts.h == ui::HAlign::Left ? r.x : ts.h == ui::HAlign::Right ? r.Right() - tw : r.x + (r.w - tw) * 0.5f;
        const float y = ts.v == ui::VAlign::Top ? r.y : ts.v == ui::VAlign::Bottom ? r.Bottom() - th : r.y + (r.h - th) * 0.5f;
        p.FillRoundRect({x - 8, y - 3, tw + 16, th + 6}, 6.f, theme::Bg.Alpha(0.8f));
    }
    p.Text(r, text, ts);
}

void KeepOrnamentOff(ui::Context& c, const Rect& r) {
    if (theme::CurrentOrnament && r.w > 0 && r.h > 0) Spots()[&c].now.push_back(r);
}

void DrawBackdropOn(ui::Context& c, const Rect& r, float corner, bool panelThings) {
    const OrnamentInfo* o = theme::CurrentOrnament;
    if (!o || r.w <= 0 || r.h <= 0) return;
    const auto it = FloatingWindows().find(&c);
    // パネルの地 (夏の砂の粒) が先、ウィンドウの絵 (シルエット) がその上 (2026-11-25: 絵が粒に埋もれない)。
    if (panelThings && o->panel) o->panel(c, r, corner);
    const bool floating = it != FloatingWindows().end() && it->second;
    const auto spots = Spots().find(&c);
    c.P().PushClipExcept(r, spots != Spots().end() ? std::span<const Rect>(spots->second.last) : std::span<const Rect>{});
    if (o->surface) {
        o->surface(c, r, corner, floating);  // (動く絵: 同じフレームの絵を r に弱く足す)
    } else {
        o->window(c, c.Viewport(), floating);
    }
    c.P().PopClip();
}

void DrawPanelFrame(ui::Context& c, const Rect& r, ui::Corners k) {
    if (r.w <= 0 || r.h <= 0) return;
    auto& p = c.P();
    auto grow = [](float v) { return v > 0 ? v + 1.f : 0.f; };  // 外の線の角: 同じ曲線を 1px 外に
    const theme::Gradient fill = theme::Gentle(theme::Panel);
    const theme::Gradient inner = theme::EdgeInner();
    const Color outer = theme::EdgeOuter();
    p.StrokeRoundRectGradient(r.Inset(-1), {grow(k.tl), grow(k.tr), grow(k.br), grow(k.bl)}, outer, outer);
    p.FillRoundRectGradient(r, k, fill.top, fill.bottom);
    DrawBackdropOn(c, r, std::max(k.bl, k.br));  // テーマの絵。内容の下に描く
    p.StrokeRoundRectGradient(r, k, inner.top, inner.bottom);
}

void DrawBar(ui::Context& c, const Rect& r, Color base) {
    const theme::Gradient g = theme::Gentle(base);
    c.P().FillRectGradient(r, g.top, g.bottom);
    DrawBackdropOn(c, r, 0, false);  // 絵だけ。細い帯には雪を積もらせない
}

namespace {

// 1 枚にまとめた絵 (IconAtlas.h)。どのウィンドウも同じ GPU のデバイスなので、絵は 1 つでよい。
// 描くときは 1 マスずつ別のビットマップに写したものを使う: 色を塗り替える道 (ColorMatrix のエフェクト) で
// 1 枚の一部を切り出すと、その四角の単位が画面の DPI で変わり、125 % / 150% の画面で隣の絵が出た (2026-11-23)。
struct Icons {
    platform::Gfx* gfx = nullptr;
    std::optional<IconAtlas> atlas;
    bool atlasRead = false;
    std::map<std::string, Microsoft::WRL::ComPtr<ID2D1Bitmap>, std::less<>> pictures;  // 絵の名前 -> その 1 マス
    uint64_t madeIn = 0;  // pictures を作った Gfx::Generation (0: まだ)
    std::set<std::string, std::less<>> missing;  // 1 枚の画像に無かった絵 (ログは 1 回だけ)
    // 白 1 色の絵を色で塗ったもの (絵の名前と色ごと)。毎フレーム効果で塗ると重いので、1 回作って覚えておく (2026-12-03)。
    platform::Image sheetPixels;  // 1 枚の画像 (先に掛けた BGRA)
    std::map<uint32_t, std::map<std::string, Microsoft::WRL::ComPtr<ID2D1Bitmap>, std::less<>>> tinted;  // 色 -> 絵の名前 -> 塗った絵
    size_t tintedCount = 0;
};

uint32_t ColorKey(Color c) {
    auto q = [](float v) { return static_cast<uint32_t>(std::lround(std::clamp(v, 0.f, 1.f) * 255.f)); };
    return q(c.r) | q(c.g) << 8 | q(c.b) << 16 | q(c.a) << 24;
}

// 1 枚の画像を 1 マスずつのビットマップに分ける (画素で写す: DPI に関係ない)。
void SplitPictures(Icons& s, ID2D1DeviceContext* dc) {
    s.pictures.clear();
    s.tinted.clear();
    s.tintedCount = 0;
    std::string why;
    auto image = dc ? platform::DecodeImage(s.gfx->Wic(), platform::ResourceBytes(IDR_ICONS), platform::PixelOrder::PremultipliedBgra, {}, &why) : std::nullopt;
    if (dc && !image) log::Warn("アイコンの画像を読めませんでした: {}", why);
    const Microsoft::WRL::ComPtr<ID2D1Bitmap> sheet = image ? platform::BitmapFromImage(dc, *image) : nullptr;
    if (!sheet || !dc) return;
    s.sheetPixels = std::move(*image);
    const UINT side = static_cast<UINT>(s.atlas->cell);
    const D2D1_SIZE_U all = sheet->GetPixelSize();
    float dpiX = 96, dpiY = 96;
    sheet->GetDpi(&dpiX, &dpiY);
    const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(sheet->GetPixelFormat(), dpiX, dpiY);
    for (const auto& [name, cell] : s.atlas->cells) {
        const UINT x = static_cast<UINT>(cell.x), y = static_cast<UINT>(cell.y);
        if (side == 0 || x + side > all.width || y + side > all.height) continue;
        Microsoft::WRL::ComPtr<ID2D1Bitmap> one;
        if (FAILED(dc->CreateBitmap(D2D1::SizeU(side, side), nullptr, 0, props, &one))) continue;
        const D2D1_RECT_U from{x, y, x + side, y + side};
        if (SUCCEEDED(one->CopyFromBitmap(nullptr, sheet.Get(), &from))) s.pictures.emplace(name, std::move(one));
    }
}
Icons& IconStore() {
    static Icons s;
    return s;
}

// 白 1 色の絵を `color` で塗ったビットマップ (色ごとに 1 回作る。作れないときは null: 効果で塗る)。
ID2D1Bitmap* TintedPicture(Icons& s, ID2D1DeviceContext* dc, std::string_view name, const IconCell& cell, ID2D1Bitmap* white, Color color) {
    const uint32_t key = ColorKey(color);
    auto& ofColor = s.tinted[key];
    if (const auto it = ofColor.find(name); it != ofColor.end()) return it->second.Get();
    const auto& img = s.sheetPixels;
    const uint32_t side = static_cast<uint32_t>(s.atlas->cell), x0 = static_cast<uint32_t>(cell.x), y0 = static_cast<uint32_t>(cell.y);
    if (!dc || side == 0 || x0 + side > img.width || y0 + side > img.height || img.pixels.size() < size_t{img.width} * img.height * 4) return nullptr;
    std::vector<uint8_t> cellPixels(size_t{side} * side * 4);
    for (uint32_t y = 0; y < side; ++y) {
        const uint8_t* row = img.pixels.data() + (size_t{y0 + y} * img.width + x0) * 4;
        std::copy(row, row + size_t{side} * 4, cellPixels.data() + size_t{y} * side * 4);
    }
    const std::vector<uint8_t> pixels = TintPixels(cellPixels, color);
    float dpiX = 96, dpiY = 96;
    white->GetDpi(&dpiX, &dpiY);
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bmp;
    if (FAILED(dc->CreateBitmap(D2D1::SizeU(side, side), pixels.data(), side * 4, D2D1::BitmapProperties(white->GetPixelFormat(), dpiX, dpiY), &bmp))) {
        return nullptr;
    }
    if (++s.tintedCount > 2048) {  // (色が際限なく増えない: 色の動くテーマなど)
        s.tinted.clear();
        s.tintedCount = 1;
    }
    return s.tinted[key].emplace(std::string(name), std::move(bmp)).first->second.Get();
}

// 絵があれば描いて true。
bool DrawPicture(ui::Context& c, const Rect& r, Icon icon, Color color, float size) {
    const std::string_view name = IconPicture(icon);
    Icons& s = IconStore();
    if (name.empty() || !s.gfx) return false;
    if (!s.atlasRead) {
        s.atlasRead = true;
        const auto bytes = platform::ResourceBytes(IDR_ICONS_INDEX);
        std::string err;
        json::ParseError pe;
        if (auto doc = json::Parse({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, &pe)) {
            s.atlas = ParseIconAtlas(*doc, &err);
        } else {
            err = std::format("{} 行 {} 文字目: {}", pe.line, pe.column, pe.message);
        }
        if (!s.atlas) log::Error("アイコンの目次を読めませんでした: {}", err);
    }
    if (!s.atlas) return false;
    if (s.madeIn != s.gfx->Generation()) {  // (初めて、または GPU を作り直した: 読めなくても毎フレームは読み直さない)
        s.madeIn = s.gfx->Generation();
        SplitPictures(s, c.P().DC());
    }
    const IconCell* cell = s.atlas->Find(name);
    if (!cell && s.missing.emplace(name).second) log::Error("アイコンの絵「{}」が 1 枚の画像にありません (tools/make_icon_atlas.ps1)", name);
    const auto picture = s.pictures.find(name);
    if (!cell || picture == s.pictures.end()) return false;
    // 画面の画素で置く: 枠の左右・上下の余りがちょうど同じになるよう、絵の一辺の画素数を枠と同じ偶奇に
    // する (2026-11-24: DIP で丸めていたので、44 の枠に 35 の絵だと片側 4、もう片側 5 になり、125 % の画面では
    // さらに画素の端数がずれて、少し左上に寄って見えた)。
    const float want = size > 0 ? size : std::min(std::round(std::min(r.w, r.h) * 0.8f), 16.f);
    float dpiX = 96, dpiY = 96;
    if (ID2D1DeviceContext* dc = c.P().DC()) dc->GetDpi(&dpiX, &dpiY);
    const float k = dpiX > 0 ? dpiX / 96.f : 1.f;
    const float left = std::round(r.x * k), top = std::round(r.y * k);
    const float boxW = std::round((r.x + r.w) * k) - left, boxH = std::round((r.y + r.h) * k) - top;
    float px = std::max(1.f, std::round(want * k));
    if (std::fmod(boxW - px, 2.f) != 0.f) px -= 1;  // (余りを偶数に: 左右に同じだけ)
    px = std::max(1.f, px);
    const float padX = (boxW - px) * 0.5f;
    const float padY = std::round((boxH - px) * 0.5f);
    const Rect dst{(left + padX) / k, (top + padY) / k, px / k, px / k};
    if (cell->color) {
        c.P().Image(picture->second.Get(), dst, color.a);
    } else if (ID2D1Bitmap* tinted = TintedPicture(s, c.P().DC(), name, *cell, picture->second.Get(), color)) {
        c.P().Image(tinted, dst);
    } else {
        c.P().ImageTinted(picture->second.Get(), dst, color);
    }
    return true;
}

}  // namespace

void InitIcons(platform::Gfx& gfx) { IconStore().gfx = &gfx; }

void DrawIcon(ui::Context& c, const Rect& r, Icon icon, Color color, float size) {
    if (DrawPicture(c, r, icon, color, size)) return;
    auto& p = c.P();
    const float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
    const float s = std::clamp(std::min(r.w, r.h) * 0.22f, 2.5f, 5.f);  // 印の半分の大きさ
    constexpr float kW = 1.6f;
    switch (icon) {
        case Icon::Close:
            p.Line(cx - s, cy - s, cx + s, cy + s, color, kW);
            p.Line(cx - s, cy + s, cx + s, cy - s, color, kW);
            break;
        case Icon::Dots:
            for (int i = -1; i <= 1; ++i) p.FillCircle(cx + static_cast<float>(i) * s * 1.25f, cy, 1.6f, color);
            break;
        case Icon::DotsVertical:
            for (int i = -1; i <= 1; ++i) p.FillCircle(cx, cy + static_cast<float>(i) * s * 1.25f, 1.6f, color);
            break;
        case Icon::ChevronDown:
            p.Line(cx - s, cy - s * 0.5f, cx, cy + s * 0.5f, color, kW);
            p.Line(cx, cy + s * 0.5f, cx + s, cy - s * 0.5f, color, kW);
            break;
        case Icon::ChevronUp:
            p.Line(cx - s, cy + s * 0.5f, cx, cy - s * 0.5f, color, kW);
            p.Line(cx, cy - s * 0.5f, cx + s, cy + s * 0.5f, color, kW);
            break;
        case Icon::ChevronRight:
            p.Line(cx - s * 0.5f, cy - s, cx + s * 0.5f, cy, color, kW);
            p.Line(cx + s * 0.5f, cy, cx - s * 0.5f, cy + s, color, kW);
            break;
        case Icon::ChevronLeft:
            p.Line(cx + s * 0.5f, cy - s, cx - s * 0.5f, cy, color, kW);
            p.Line(cx - s * 0.5f, cy, cx + s * 0.5f, cy + s, color, kW);
            break;
        case Icon::Dash:  // 「一部はいい、一部はだめ」 (まとめて編集しているもののチェックボックス)
            p.Line(cx - s, cy, cx + s, cy, color, 2.f);
            break;
        case Icon::Check:
            p.Line(cx - s, cy, cx - s * 0.3f, cy + s * 0.7f, color, 2.f);
            p.Line(cx - s * 0.3f, cy + s * 0.7f, cx + s, cy - s * 0.8f, color, 2.f);
            break;
        case Icon::Plus:
            p.Line(cx - s, cy, cx + s, cy, color, kW);
            p.Line(cx, cy - s, cx, cy + s, color, kW);
            break;
        case Icon::Grip:  // つかんでドラッグするもの: 短い線が 3 本
            for (int i = -1; i <= 1; ++i) p.Line(cx - s, cy + static_cast<float>(i) * s * 0.75f, cx + s, cy + static_cast<float>(i) * s * 0.75f, color, 1.3f);
            break;
        case Icon::Menu:  // 隠した一覧を出す: 長めの線が 3 本
            for (int i = -1; i <= 1; ++i) p.Line(cx - s * 1.3f, cy + static_cast<float>(i) * s, cx + s * 1.3f, cy + static_cast<float>(i) * s, color, kW);
            break;
        case Icon::Object: {
            const float rr = std::min(r.w, r.h) * 0.27f;
            p.StrokeRoundRect({cx - rr, cy - rr, rr * 2, rr * 2}, rr, color, 1.3f);
            break;
        }
        case Icon::Play: {  // 右向きの三角
            ui::Path tri;
            tri.Begin({cx - s * 0.8f, cy - s * 1.1f});
            tri.Line({cx + s * 1.1f, cy});
            tri.Line({cx - s * 0.8f, cy + s * 1.1f});
            p.FillPath(tri, color);
            break;
        }
        case Icon::Pause:  // 2 本の棒
            p.FillRect({cx - s * 0.95f, cy - s * 1.05f, s * 0.7f, s * 2.1f}, color);
            p.FillRect({cx + s * 0.25f, cy - s * 1.05f, s * 0.7f, s * 2.1f}, color);
            break;
        case Icon::Step: {  // 小さめの三角と棒: 1 フレーム進める
            ui::Path tri;
            tri.Begin({cx - s * 1.0f, cy - s * 1.0f});
            tri.Line({cx + s * 0.5f, cy});
            tri.Line({cx - s * 1.0f, cy + s * 1.0f});
            p.FillPath(tri, color);
            p.FillRect({cx + s * 0.6f, cy - s * 1.0f, s * 0.5f, s * 2.0f}, color);
            break;
        }
        case Icon::Stop:  // 四角
            p.FillRect({cx - s * 0.9f, cy - s * 0.9f, s * 1.8f, s * 1.8f}, color);
            break;
        case Icon::Folder: {
            // 横から見たフォルダー: 本体と、左上のタブ。
            const float h = std::min(r.w, r.h) * 0.34f;
            const float x0 = cx - h * 1.1f, x1 = cx + h * 1.1f, y0 = cy - h * 0.55f, y1 = cy + h * 0.8f;
            p.StrokeRoundRect({x0, y0, x1 - x0, y1 - y0}, 1.5f, color, 1.3f);
            p.Line(x0, y0 + 0.5f, x0 + h * 0.15f, y0 - h * 0.35f, color, 1.3f);
            p.Line(x0 + h * 0.15f, y0 - h * 0.35f, x0 + h * 0.85f, y0 - h * 0.35f, color, 1.3f);
            p.Line(x0 + h * 0.85f, y0 - h * 0.35f, x0 + h * 1.05f, y0, color, 1.3f);
            break;
        }
        case Icon::File:
        case Icon::Text: {
            // 右上の角が折れたページ (+ 文字の行)。
            const float h = std::min(r.w, r.h) * 0.36f;
            const float x0 = cx - h * 0.72f, x1 = cx + h * 0.72f, y0 = cy - h, y1 = cy + h, f = h * 0.5f;
            p.Line(x0, y0, x1 - f, y0, color, 1.3f);
            p.Line(x1 - f, y0, x1, y0 + f, color, 1.3f);
            p.Line(x1, y0 + f, x1, y1, color, 1.3f);
            p.Line(x1, y1, x0, y1, color, 1.3f);
            p.Line(x0, y1, x0, y0, color, 1.3f);
            p.Line(x1 - f, y0, x1 - f, y0 + f, color, 1.1f);
            p.Line(x1 - f, y0 + f, x1, y0 + f, color, 1.1f);
            if (icon == Icon::Text) {
                for (int i = 0; i < 3; ++i) {
                    const float ly = cy - h * 0.05f + static_cast<float>(i) * h * 0.38f;
                    p.Line(x0 + h * 0.3f, ly, x1 - h * 0.3f, ly, color, 1.1f);
                }
            }
            break;
        }
        case Icon::Image: {
            // 絵: 枠と、山と、太陽。
            const float h = std::min(r.w, r.h) * 0.36f;
            const float x0 = cx - h * 1.05f, x1 = cx + h * 1.05f, y0 = cy - h * 0.8f, y1 = cy + h * 0.8f;
            p.StrokeRoundRect({x0, y0, x1 - x0, y1 - y0}, 1.5f, color, 1.3f);
            p.Line(x0 + h * 0.2f, y1 - h * 0.2f, cx - h * 0.25f, cy - h * 0.05f, color, 1.3f);
            p.Line(cx - h * 0.25f, cy - h * 0.05f, cx + h * 0.2f, y1 - h * 0.55f, color, 1.3f);
            p.Line(cx + h * 0.2f, y1 - h * 0.55f, cx + h * 0.45f, cy + h * 0.15f, color, 1.3f);
            p.Line(cx + h * 0.45f, cy + h * 0.15f, x1 - h * 0.2f, y1 - h * 0.2f, color, 1.3f);
            p.FillCircle(cx + h * 0.5f, cy - h * 0.35f, h * 0.17f, color);
            break;
        }
        case Icon::Audio: {
            // 音符: 頭と、棒と、旗。
            const float h = std::min(r.w, r.h) * 0.36f;
            const float sx = cx + h * 0.3f;
            p.FillCircle(cx - h * 0.05f, cy + h * 0.62f, h * 0.36f, color);
            p.Line(sx, cy + h * 0.6f, sx, cy - h, color, 1.3f);
            p.Line(sx, cy - h, sx + h * 0.55f, cy - h * 0.55f, color, 1.3f);
            break;
        }
        case Icon::Font: {
            // 文字の A。
            const float h = std::min(r.w, r.h) * 0.36f;
            p.Line(cx - h * 0.75f, cy + h, cx, cy - h, color, 1.4f);
            p.Line(cx, cy - h, cx + h * 0.75f, cy + h, color, 1.4f);
            p.Line(cx - h * 0.4f, cy + h * 0.25f, cx + h * 0.4f, cy + h * 0.25f, color, 1.3f);
            break;
        }
        case Icon::Camera: {
            // 横から見たフィルム用カメラ: 本体と、その右のレンズの円錐。
            const float h = std::min(r.w, r.h) * 0.36f;
            const float bx = cx - h * 1.0f, bw = h * 1.25f, by = cy - h * 0.55f, bh = h * 1.1f;
            p.StrokeRoundRect({bx, by, bw, bh}, h * 0.15f, color, 1.3f);
            ui::Path lens;
            lens.Begin({bx + bw, cy - h * 0.18f});
            lens.Line({cx + h * 0.95f, cy - h * 0.55f});
            lens.Line({cx + h * 0.95f, cy + h * 0.55f});
            lens.Line({bx + bw, cy + h * 0.18f});
            p.FillPath(lens, color);
            break;
        }
        case Icon::Light: {
            // 太陽: 丸い中心と、短い光が 8 本。
            const float h = std::min(r.w, r.h) * 0.38f;
            p.FillCircle(cx, cy, h * 0.42f, color);
            for (int i = 0; i < 8; ++i) {
                const float a = static_cast<float>(i) * 0.785398f;
                const float ca = std::cos(a), sa = std::sin(a);
                p.Line(cx + ca * h * 0.66f, cy + sa * h * 0.66f, cx + ca * h, cy + sa * h, color, 1.3f);
            }
            break;
        }
        case Icon::Point: {
            // 場所だけで他には何もない印: 輪と、その中の点と、まわりの短い目盛り 4 つ (照準)。
            const float h = std::min(r.w, r.h) * 0.38f, ring = h * 0.62f;
            p.StrokeRoundRect({cx - ring, cy - ring, ring * 2, ring * 2}, ring, color, 1.3f);
            p.FillCircle(cx, cy, h * 0.16f, color);
            p.Line(cx, cy - h, cx, cy - ring, color, 1.3f);
            p.Line(cx, cy + ring, cx, cy + h, color, 1.3f);
            p.Line(cx - h, cy, cx - ring, cy, color, 1.3f);
            p.Line(cx + ring, cy, cx + h, cy, color, 1.3f);
            break;
        }
        case Icon::Scene: {
            // シーン: 2 枚の層 (斜めから見た平らな四角) が、重なっている。
            const float h = std::min(r.w, r.h) * 0.36f;
            for (const float dy : {-h * 0.3f, h * 0.3f}) {
                const float x[4] = {cx, cx + h, cx, cx - h};
                const float y[4] = {cy + dy - h * 0.5f, cy + dy, cy + dy + h * 0.5f, cy + dy};
                for (int i = 0; i < 4; ++i) p.Line(x[i], y[i], x[(i + 1) % 4], y[(i + 1) % 4], color, 1.3f);
            }
            break;
        }
        case Icon::Effect: {
            // きらめき: 大きな 4 つ角の星 (辺がへこんでいる) と、右上の小さな星。
            auto star = [&](float sx, float sy, float big, float waist) {
                ui::Path s;
                s.Begin({sx, sy - big});
                s.Line({sx + waist, sy - waist});
                s.Line({sx + big, sy});
                s.Line({sx + waist, sy + waist});
                s.Line({sx, sy + big});
                s.Line({sx - waist, sy + waist});
                s.Line({sx - big, sy});
                s.Line({sx - waist, sy - waist});
                p.FillPath(s, color);
            };
            const float h = std::min(r.w, r.h) * 0.38f;
            star(cx - h * 0.2f, cy + h * 0.15f, h * 0.85f, h * 0.2f);
            star(cx + h * 0.65f, cy - h * 0.6f, h * 0.38f, h * 0.1f);
            break;
        }
        case Icon::Square: {
            // 平面の上のもの: 少し回した四角 (UI の箱ではない)。
            const float h = std::min(r.w, r.h) * 0.36f;
            const float x[4] = {cx, cx + h, cx, cx - h};
            const float y[4] = {cy - h, cy, cy + h, cy};
            for (int i = 0; i < 4; ++i) p.Line(x[i], y[i], x[(i + 1) % 4], y[(i + 1) % 4], color, 1.3f);
            p.FillCircle(cx, cy, h * 0.18f, color);
            break;
        }
        case Icon::Brush: {
            // 筆: 右上から斜めの柄、金具 (太い短い線)、左下に向かって細くなる穂先。
            const float h = std::min(r.w, r.h) * 0.36f;
            p.Line(cx + h * 0.95f, cy - h * 0.95f, cx + h * 0.1f, cy - h * 0.1f, color, 1.8f);
            p.Line(cx + h * 0.15f, cy - h * 0.15f, cx - h * 0.15f, cy + h * 0.15f, color, 3.2f);
            const float d = 0.7071f;  // (左下へ (-d, d)、横へ (d, d))
            const float bx = cx - h * 0.15f, by = cy + h * 0.15f, wide = h * 0.3f;
            ui::Path tip;
            tip.Begin({bx + d * wide, by + d * wide});
            tip.Line({bx - d * h * 0.45f + d * wide * 0.8f, by + d * h * 0.45f + d * wide * 0.8f});
            tip.Line({bx - d * h * 0.95f, by + d * h * 0.95f});
            tip.Line({bx - d * h * 0.45f - d * wide * 0.8f, by + d * h * 0.45f - d * wide * 0.8f});
            tip.Line({bx - d * wide, by - d * wide});
            p.FillPath(tip, color);
            break;
        }
        case Icon::Eraser: {
            // 消しゴム: 斜めに置いた長方形 (左下の 3 分の 1 は塗る) と、下の線 (消した跡)。
            const float h = std::min(r.w, r.h) * 0.36f, d = 0.7071f;
            const float ax = d, ay = -d;          // 長い向き (右上へ)
            const float nx = d, ny = d;           // 短い向き
            const float len = h * 0.95f, half = h * 0.42f;
            const float ox = cx - h * 0.05f, oy = cy - h * 0.1f;
            auto at = [&](float u, float v) { return Vec2{ox + ax * u + nx * v, oy + ay * u + ny * v}; };
            const Vec2 c0 = at(-len, -half), c1 = at(len, -half), c2 = at(len, half), c3 = at(-len, half);
            ui::Path filled;
            const Vec2 m0 = at(-len * 0.3f, -half), m1 = at(-len * 0.3f, half);
            filled.Begin(c0);
            filled.Line(m0);
            filled.Line(m1);
            filled.Line(c3);
            p.FillPath(filled, color);
            const Vec2 q[4] = {c0, c1, c2, c3};
            for (int i = 0; i < 4; ++i) p.Line(q[i].x, q[i].y, q[(i + 1) % 4].x, q[(i + 1) % 4].y, color, 1.4f);
            p.Line(cx - h * 0.2f, cy + h * 0.95f, cx + h * 0.95f, cy + h * 0.95f, color, 1.4f);
            break;
        }
        case Icon::Pen: {
            // ペン (囲む): 3 つの点を線でつないだ形と、その角の小さな四角。
            const float h = std::min(r.w, r.h) * 0.36f;
            const Vec2 q[3] = {{cx - h * 0.9f, cy + h * 0.7f}, {cx - h * 0.15f, cy - h * 0.85f}, {cx + h * 0.9f, cy + h * 0.45f}};
            for (int i = 0; i < 3; ++i) p.Line(q[i].x, q[i].y, q[(i + 1) % 3].x, q[(i + 1) % 3].y, color, 1.4f);
            const float k = std::max(2.f, h * 0.22f);
            for (const Vec2& v : q) p.FillRect({v.x - k, v.y - k, k * 2, k * 2}, color);
            break;
        }
        case Icon::Route: {
            // 経路: 左下の点から右上の点へ、角で 2 回曲がる線。両端は丸。
            const float h = std::min(r.w, r.h) * 0.36f;
            const Vec2 q[4] = {{cx - h * 0.85f, cy + h * 0.75f}, {cx - h * 0.1f, cy + h * 0.2f}, {cx + h * 0.15f, cy - h * 0.35f}, {cx + h * 0.85f, cy - h * 0.75f}};
            for (int i = 0; i < 3; ++i) p.Line(q[i].x, q[i].y, q[i + 1].x, q[i + 1].y, color, 1.5f);
            const float k = std::max(2.f, h * 0.24f);
            p.FillCircle(q[0].x, q[0].y, k, color);
            p.FillCircle(q[3].x, q[3].y, k, color);
            break;
        }
        case Icon::TileRect: {
            // 四角で塗る: 四角の輪郭と、4 つの角の小さな四角 (ドラッグで広げる角)。
            const float h = std::min(r.w, r.h) * 0.34f;
            const float x0 = cx - h, x1 = cx + h, y0 = cy - h * 0.8f, y1 = cy + h * 0.8f;
            p.StrokeRect({x0, y0, x1 - x0, y1 - y0}, color, 1.4f);
            const float k = std::max(1.8f, h * 0.2f);
            for (const float x : {x0, x1}) {
                for (const float y : {y0, y1}) p.FillRect({x - k, y - k, k * 2, k * 2}, color);
            }
            break;
        }
        case Icon::Fill: {
            // 傾けたバケツ (ひし形の胴と取っ手) と、右下に落ちるしずく。
            const float h = std::min(r.w, r.h) * 0.36f;
            const Vec2 q[4] = {{cx - h * 0.85f, cy + h * 0.05f}, {cx - h * 0.1f, cy - h * 0.7f}, {cx + h * 0.65f, cy + h * 0.05f}, {cx - h * 0.1f, cy + h * 0.8f}};
            ui::Path body;
            body.Begin(q[0]);
            for (int i = 1; i < 4; ++i) body.Line(q[i]);
            p.FillPath(body, color.Alpha(color.a * 0.45f));
            for (int i = 0; i < 4; ++i) p.Line(q[i].x, q[i].y, q[(i + 1) % 4].x, q[(i + 1) % 4].y, color, 1.4f);
            p.Line(cx - h * 0.1f, cy - h * 0.7f, cx - h * 0.45f, cy - h * 1.0f, color, 1.4f);
            p.FillCircle(cx + h * 0.85f, cy + h * 0.6f, h * 0.24f, color);
            break;
        }
        case Icon::Dice: {
            // さいころの 5 の目。
            const float h = std::min(r.w, r.h) * 0.34f;
            p.StrokeRect({cx - h, cy - h, h * 2, h * 2}, color, 1.4f);
            const float k = std::max(1.3f, h * 0.16f), o = h * 0.52f;
            for (const Vec2 d : {Vec2{-o, -o}, Vec2{o, -o}, Vec2{0, 0}, Vec2{-o, o}, Vec2{o, o}}) p.FillCircle(cx + d.x, cy + d.y, k, color);
            break;
        }
        case Icon::Picker: {
            // スポイト: 右上の丸いゴム (塗る) と、左下へ伸びる細い管。
            const float h = std::min(r.w, r.h) * 0.36f, d = 0.7071f;
            p.FillCircle(cx + h * 0.6f, cy - h * 0.6f, h * 0.32f, color);
            p.Line(cx + h * 0.25f, cy - h * 0.25f, cx - h * 0.75f, cy + h * 0.75f, color, 2.4f);
            p.Line(cx + h * 0.2f + d * h * 0.3f, cy - h * 0.2f + d * h * 0.3f, cx + h * 0.2f - d * h * 0.3f, cy - h * 0.2f - d * h * 0.3f, color, 1.6f);
            p.FillCircle(cx - h * 0.9f, cy + h * 0.9f, 1.4f, color);
            break;
        }
        case Icon::Bug: {
            // 虫: 胴 (角を丸めた縦長の形) と頭、左右に 3 本ずつの足、2 本の触角。
            const float h = std::min(r.w, r.h) * 0.36f;
            const float w2 = h * 0.5f, top = cy - h * 0.35f, bottom = cy + h * 0.95f;
            p.FillRoundRect({cx - w2, top, w2 * 2, bottom - top}, w2, color);
            p.FillCircle(cx, cy - h * 0.62f, h * 0.3f, color);
            for (const float side : {-1.f, 1.f}) {
                const float edge = cx + side * w2;
                p.Line(edge, top + h * 0.25f, edge + side * h * 0.45f, top - h * 0.05f, color, 1.4f);
                p.Line(edge, cy + h * 0.25f, edge + side * h * 0.55f, cy + h * 0.25f, color, 1.4f);
                p.Line(edge, bottom - h * 0.3f, edge + side * h * 0.45f, bottom + h * 0.05f, color, 1.4f);
                p.Line(cx + side * h * 0.15f, cy - h * 0.85f, cx + side * h * 0.45f, cy - h * 1.1f, color, 1.4f);
            }
            break;
        }
        case Icon::Eye:
        case Icon::EyeOff: {
            // 目: 上下の弧 (レンズの形) と黒目。隠しているときは斜めの線を重ね、少し薄く。
            const float h = std::min(r.w, r.h) * 0.38f;
            std::vector<Vec2> top, bottom;
            for (int i = 0; i <= 12; ++i) {
                const float t = -1.f + 2.f * i / 12.f;
                const float y = h * 0.62f * (1.f - t * t);
                top.push_back({cx + t * h, cy - y});
                bottom.push_back({cx + t * h, cy + y});
            }
            const ui::Color col = icon == Icon::EyeOff ? color.Alpha(color.a * 0.55f) : color;
            p.Polyline(top, col, 1.4f);
            p.Polyline(bottom, col, 1.4f);
            p.FillCircle(cx, cy, h * 0.3f, col);
            if (icon == Icon::EyeOff) p.Line(cx - h * 0.85f, cy + h * 0.85f, cx + h * 0.85f, cy - h * 0.85f, color, 1.6f);
            break;
        }
        case Icon::Line: {
            // 直線: 左下から右上への線と、両端の小さな四角。
            const float h = std::min(r.w, r.h) * 0.36f;
            p.Line(cx - h * 0.8f, cy + h * 0.8f, cx + h * 0.8f, cy - h * 0.8f, color, 1.6f);
            const float k = std::max(1.8f, h * 0.2f);
            for (const float d : {-0.8f, 0.8f}) p.FillRect({cx + d * h - k, cy - d * h - k, k * 2, k * 2}, color);
            break;
        }
        case Icon::Shapes: {
            // 図形: 左上の四角の輪郭と、右下に重ねた丸。
            const float h = std::min(r.w, r.h) * 0.36f;
            p.StrokeRect({cx - h, cy - h, h * 1.2f, h * 1.2f}, color, 1.4f);
            p.FillCircle(cx + h * 0.35f, cy + h * 0.35f, h * 0.62f, color);
            break;
        }
        case Icon::Gradient: {
            const float h = std::min(r.w, r.h) * 0.36f;
            p.StrokeRect({cx - h, cy - h * 0.75f, h * 2, h * 1.5f}, color, 1.4f);
            for (int i = 0; i < 6; ++i) {  // (左ほど太い線: 濃い → 薄い)
                const float x = cx - h + h * 0.2f + static_cast<float>(i) * h * 0.3f;
                p.Line(x, cy - h * 0.75f, x, cy + h * 0.75f, color, std::max(0.6f, 2.4f - static_cast<float>(i) * 0.4f));
            }
            break;
        }
        case Icon::SelectRect: {
            const float h = std::min(r.w, r.h) * 0.34f;
            const float d = h * 0.32f;
            for (float t = -h; t < h - 1e-3f; t += d * 2) {  // (点線の四角)
                const float e = std::min(t + d, h);
                p.Line(cx + t, cy - h, cx + e, cy - h, color, 1.5f);
                p.Line(cx + t, cy + h, cx + e, cy + h, color, 1.5f);
                p.Line(cx - h, cy + t, cx - h, cy + e, color, 1.5f);
                p.Line(cx + h, cy + t, cx + h, cy + e, color, 1.5f);
            }
            break;
        }
        case Icon::Lasso: {
            const float h = std::min(r.w, r.h) * 0.36f;
            constexpr int kSeg = 16;
            for (int i = 0; i < kSeg; i += 2) {  // (点線の輪)
                const float a0 = 6.2831853f * static_cast<float>(i) / kSeg, a1 = 6.2831853f * static_cast<float>(i + 1) / kSeg;
                p.Line(cx + std::cos(a0) * h, cy - h * 0.2f + std::sin(a0) * h * 0.6f, cx + std::cos(a1) * h, cy - h * 0.2f + std::sin(a1) * h * 0.6f, color,
                       1.5f);
            }
            p.Line(cx - h * 0.3f, cy + h * 0.35f, cx - h * 0.55f, cy + h, color, 1.5f);
            break;
        }
        case Icon::Swap: {
            // 右回りに追いかけ合う 2 本の弧。先に矢じり。
            const float h = std::min(r.w, r.h) * 0.34f;
            constexpr float kHalf = 3.1415927f, kGapAngle = 0.3f;
            constexpr int kSteps = 12;
            for (int k = 0; k < 2; ++k) {
                const float a0 = kHalf * static_cast<float>(k) + kGapAngle, a1 = kHalf * static_cast<float>(k + 1) - kGapAngle;
                std::vector<Vec2> arc;
                for (int i = 0; i <= kSteps; ++i) {
                    const float a = a0 + (a1 - a0) * static_cast<float>(i) / kSteps;
                    arc.push_back({cx + std::cos(a) * h, cy + std::sin(a) * h});
                }
                p.Polyline(arc, color, 1.6f);
                const Vec2 tip = arc.back();
                const float back = a1 + kHalf * 1.5f;  // 進む向きの反対
                std::vector<Vec2> head;
                for (const float side : {-0.75f, 0.75f}) {
                    if (side > 0) head.push_back(tip);
                    head.push_back({tip.x + std::cos(back + side) * h * 0.6f, tip.y + std::sin(back + side) * h * 0.6f});
                }
                p.Polyline(head, color, 1.6f);
            }
            break;
        }
        case Icon::PopOut:
        case Icon::PopIn: {
            // 右上の開いた四角と、その角を通る矢印 (出る: 先が右上 / 戻る: 先が左下)。
            const float h = std::min(r.w, r.h) * 0.32f;
            const std::vector<Vec2> box{{cx, cy - h}, {cx - h, cy - h}, {cx - h, cy + h}, {cx + h, cy + h}, {cx + h, cy}};
            p.Polyline(box, color, 1.3f);
            const float ax = cx - h * 0.15f, ay = cy + h * 0.15f, bx = cx + h * 1.05f, by = cy - h * 1.05f;
            p.Line(ax, ay, bx, by, color, 1.4f);
            const float k = h * 0.65f;
            const std::vector<Vec2> head = icon == Icon::PopOut ? std::vector<Vec2>{{bx - k, by}, {bx, by}, {bx, by + k}}
                                                                : std::vector<Vec2>{{ax, ay - k}, {ax, ay}, {ax + k, ay}};
            p.Polyline(head, color, 1.4f);
            break;
        }
        case Icon::Transform: {
            const float h = std::min(r.w, r.h) * 0.34f;
            p.StrokeRect({cx - h, cy - h, h * 2, h * 2}, color, 1.2f);
            const float k = std::max(1.8f, h * 0.22f);
            for (const float sx : {-1.f, 1.f}) {
                for (const float sy : {-1.f, 1.f}) p.FillRect({cx + sx * h - k, cy + sy * h - k, k * 2, k * 2}, color);
            }
            break;
        }
        case Icon::Hand: {
            // 手のひら: 角を丸めた手のひらと、上へ伸びる 4 本の指と横の親指。
            const float h = std::min(r.w, r.h) * 0.38f;
            const float fw = h * 0.32f;
            p.FillRoundRect({cx - h * 0.7f, cy - h * 0.05f, h * 1.3f, h * 1.0f}, h * 0.35f, color);
            const float tops[4] = {0.55f, 0.85f, 0.8f, 0.55f};
            for (int i = 0; i < 4; ++i) {
                const float fx = cx - h * 0.7f + i * (h * 1.3f - fw) / 3.f;
                p.FillRoundRect({fx, cy - h * tops[i], fw, h * tops[i] + h * 0.2f}, fw * 0.5f, color);
            }
            p.Line(cx - h * 0.65f, cy + h * 0.35f, cx - h * 1.0f, cy - h * 0.05f, color, fw);
            break;
        }
        case Icon::Cube: {
            // 角の上から見た形: 輪郭 (六角形) と、手前の角の 3 本の辺。
            const float h = std::min(r.w, r.h) * 0.36f, k = h * 0.866f;
            const float x[6] = {cx, cx + k, cx + k, cx, cx - k, cx - k};
            const float y[6] = {cy - h, cy - h * 0.5f, cy + h * 0.5f, cy + h, cy + h * 0.5f, cy - h * 0.5f};
            for (int i = 0; i < 6; ++i) p.Line(x[i], y[i], x[(i + 1) % 6], y[(i + 1) % 6], color, 1.3f);
            p.Line(cx, cy, x[1], y[1], color, 1.3f);
            p.Line(cx, cy, x[5], y[5], color, 1.3f);
            p.Line(cx, cy, x[3], y[3], color, 1.3f);
            break;
        }
    }
}

bool Button(ui::Context& c, std::string_view idStr, const Rect& r, std::wstring_view label, ButtonKind kind, bool enabled) {
    auto& p = c.P();
    ui::Context::ButtonResult b;
    if (enabled) b = c.ButtonBehavior(c.MakeId(idStr), r);
    const bool down = b.held && b.hovered;

    Color fg = theme::Text;
    switch (kind) {
        case ButtonKind::Primary:
            DrawSurface(c, r, down ? Surface::AccentPressed : b.hovered ? Surface::AccentHovered : Surface::Accent);
            fg = theme::OnAccent();
            break;
        case ButtonKind::Secondary:
            DrawSurface(c, r, down ? Surface::Pressed : b.hovered ? Surface::Hovered : Surface::Raised);
            break;
        case ButtonKind::Ghost:
            if (b.hovered) DrawSurface(c, r, down ? Surface::Pressed : Surface::Hovered);
            // 箱を描かない間だけ、後ろにテーマの絵を出さない (箱のあるボタンは箱が絵を隠す。穴をあけると、積もった雪
            // などが四角く欠けて見えた: 2026-11-26)。
            if (!b.hovered) KeepOrnamentOff(c, r);
            fg = b.hovered ? theme::Text : theme::TextDim;
            break;
    }
    if (!enabled) {
        // 無効なボタンは同じ箱で、背景と混ぜて薄くしたもの。
        p.FillRoundRect(r, theme::Radius, theme::Bg.Alpha(0.55f));
        fg = theme::TextFaint;
    }
    ui::TextStyle ts;
    ts.size = theme::FontSize;
    ts.bold = kind == ButtonKind::Primary;
    ts.h = ui::HAlign::Center;
    ts.color = fg;
    p.Text(r.Inset(6, down ? 1.f : 0.f, 6, down ? -1.f : 0.f), label, ts);
    return enabled && b.clicked;
}

bool PresetButton(ui::Context& c, std::string_view idStr, const Rect& r, std::wstring_view name, std::wstring_view detail, bool selected) {
    auto& p = c.P();
    const ui::Context::ButtonResult b = c.ButtonBehavior(c.MakeId(idStr), r);
    const bool down = b.held && b.hovered;
    DrawSurface(c, r, down ? Surface::Pressed : selected ? Surface::Selected : b.hovered ? Surface::Hovered : Surface::Raised);
    const Rect inner = r.Inset(10, 0, 10, 0);
    ui::TextStyle ts;
    ts.size = theme::FontSize;
    ts.bold = selected;
    ts.color = theme::Text;
    ts.ellipsis = true;
    const float detailW = std::min(inner.w * 0.6f, std::ceil(p.TextWidth(detail, theme::FontSize - 1)) + 2);
    p.Text({inner.x, inner.y, inner.w - detailW - 6, inner.h}, name, ts);
    ui::TextStyle ds;
    ds.size = theme::FontSize - 1;
    ds.h = ui::HAlign::Right;
    ds.color = selected ? theme::Text : theme::TextDim;
    ds.ellipsis = true;
    p.Text({inner.Right() - detailW, inner.y, detailW, inner.h}, detail, ds);
    return b.clicked;
}

// Button と Segmented の文字の大きさと、その左右の余白 (描くのと幅を測るので同じ値)。
constexpr float kButtonPad = 10.f, kSegmentText = 12.f, kSegmentPad = 8.f;

float ButtonWidth(ui::Context& c, std::wstring_view label) { return std::ceil(c.P().TextWidth(label, theme::FontSize, true)) + 2 * kButtonPad; }

float SegmentedWidth(ui::Context& c, std::span<const std::wstring_view> labels) {
    float widest = 0;
    for (const std::wstring_view l : labels) widest = std::max(widest, c.P().TextWidth(l, kSegmentText, true));
    return (std::ceil(widest) + 2 * kSegmentPad) * static_cast<float>(labels.size()) + 4.f;
}

int Segmented(ui::Context& c, std::string_view idStr, const Rect& r, std::span<const std::wstring_view> labels, int selected,
              std::span<const std::wstring_view> tooltips) {
    if (labels.empty()) return -1;
    DrawSurface(c, r, Surface::Popup);
    const float w = (r.w - 4.f) / static_cast<float>(labels.size());
    int clicked = -1;
    for (size_t i = 0; i < labels.size(); ++i) {
        const Rect seg{r.x + 2.f + w * static_cast<float>(i), r.y + 2.f, w, r.h - 4.f};
        const auto b = c.ButtonBehavior(c.MakeId(std::string(idStr) + "#" + std::to_string(i)), seg);
        const bool on = static_cast<int>(i) == selected;
        const bool down = b.held && b.hovered;
        if (on) {
            DrawSurface(c, seg, down ? Surface::AccentPressed : b.hovered ? Surface::AccentHovered : Surface::Accent, theme::Radius - 1.f);
        } else if (b.hovered) {
            DrawSurface(c, seg, down ? Surface::Pressed : Surface::Hovered, theme::Radius - 1.f);
        }
        ui::TextStyle ts;
        ts.size = kSegmentText;
        ts.bold = on;
        ts.h = ui::HAlign::Center;
        ts.color = on ? theme::OnAccent() : b.hovered ? theme::Text : theme::TextDim;
        c.P().Text(seg.Inset(4, 0, 4, 0), labels[i], ts);
        if (b.hovered && i < tooltips.size() && !tooltips[i].empty()) Tooltip(c, tooltips[i]);
        if (b.clicked) clicked = static_cast<int>(i);
    }
    return clicked;
}

void ProgressBar(ui::Context& c, const Rect& r, float fraction) {
    const float f = std::clamp(fraction, 0.f, 1.f);
    const float radius = std::min(r.h * 0.5f, theme::Radius);
    DrawSurface(c, r, Surface::Sunken, radius);
    if (f > 0.f) DrawSurface(c, {r.x, r.y, std::max(r.h, r.w * f), r.h}, Surface::Accent, radius);
}

namespace {
void InfoRowIn(ui::Context& c, const Rect& r, std::wstring_view label, std::wstring_view value, float labelWidth, ui::Color valueColor) {
    ui::TextStyle ls;
    ls.size = 12;
    ls.color = theme::TextDim;
    ls.v = ui::VAlign::Center;
    const float lw = std::min(labelWidth, r.w * 0.5f);
    c.P().Text({r.x, r.y, lw - 6, r.h}, label, ls);
    ui::TextStyle vs = ls;
    vs.color = valueColor;
    c.P().Text({r.x + lw, r.y, r.w - lw, r.h}, value, vs);
}
}  // namespace

void InfoRow(ui::Context& c, const Rect& r, std::wstring_view label, std::wstring_view value, float labelWidth, bool lit) {
    InfoRowIn(c, r, label, value, labelWidth, lit ? theme::Accent : theme::Text);
}

void InfoRowDanger(ui::Context& c, const Rect& r, std::wstring_view label, std::wstring_view value, float labelWidth) {
    InfoRowIn(c, r, label, value, labelWidth, theme::Danger);
}

bool FolderTab(ui::Context& c, std::string_view idStr, const Rect& r, std::wstring_view label, bool selected, float radius) {
    const auto b = c.ButtonBehavior(c.MakeId(idStr), r);
    auto& p = c.P();
    const ui::Corners top{radius, radius, 0, 0};
    if (selected) {
        // シート自身の塗りを、少し下まで伸ばす (つなぎ目に線が出ないように)。
        const theme::Gradient fill = theme::Gentle(theme::Panel);
        const Rect joined{r.x, r.y, r.w, r.h + 2};
        p.StrokeRoundRectGradient(joined.Inset(-1, -1, -1, 0), {radius + 1, radius + 1, 0, 0}, theme::EdgeOuter(), theme::EdgeOuter());
        p.FillRoundRectGradient(joined, top, fill.top, fill.top);
        p.StrokeRoundRectGradient(joined, top, theme::EdgeInner().top, fill.top);
        p.FillRect({r.x + 1, r.Bottom() - 1, r.w - 2, 4}, fill.top);
    } else {
        const Color base = b.hovered ? theme::Hover : theme::Sidebar;
        const theme::Gradient fill = theme::Gentle(base);
        p.FillRoundRectGradient(r, top, fill.top, fill.bottom);
        p.StrokeRoundRectGradient(r, top, theme::Border, theme::Border);
    }
    ui::TextStyle ts;
    ts.size = 12;
    ts.bold = selected;
    ts.color = selected ? theme::Text : b.hovered ? theme::Text : theme::TextDim;
    ts.h = ui::HAlign::Center;
    ts.v = ui::VAlign::Center;
    p.Text(r.Inset(6, 2, 6, 0), label, ts);
    return b.clicked;
}

void DrawFolderSheet(ui::Context& c, const Rect& r, float radius, bool squareTopLeft) {
    DrawPanelFrame(c, r, {squareTopLeft ? 0.f : radius, radius, radius, radius});
}

FolderWindowLayout DrawFolderWindow(ui::Context& c, float width, float height, std::span<const std::wstring> titles, int& tab, std::wstring_view status,
                                    const std::function<void()>& close) {
    const FolderWindowLayout l = LayoutFolderWindow(width, height, static_cast<int>(titles.size()));
    DrawBar(c, {0, 0, width, height}, theme::Sidebar);  // (図形の縁の下)
    tab = std::clamp(tab, 0, l.tabCount - 1);
    auto title = [&](int i) { return i < static_cast<int>(titles.size()) ? titles[static_cast<size_t>(i)] : std::wstring(); };
    // 選ばれていないタブ、シート、その上に選ばれたタブ (つなげる: 間に線を引かない)。
    int chosen = tab;
    for (int i = 0; i < l.tabCount; ++i) {
        if (i != tab && FolderTab(c, std::format("folder.tab{}", i), l.tabs[i], title(i), false, kFolderTabRadius)) chosen = i;
    }
    DrawFolderSheet(c, l.body, kFolderBodyRadius, tab == 0);
    FolderTab(c, std::format("folder.tab{}", tab), l.tabs[tab], title(tab), true, kFolderTabRadius);
    ui::TextStyle ts;
    ts.size = 12;
    ts.color = theme::TextDim;
    ts.v = ui::VAlign::Center;
    c.P().Text(l.grip.Inset(14, 0, 4, 0), status, ts);
    if (IconButton(c, "folder.close", l.close, Icon::Close) && close) close();
    tab = chosen;
    return l;
}

void LineGraph(ui::Context& c, const Rect& r, std::span<const float> a, std::span<const float> b, float top, std::span<const float> guides) {
    DrawSurface(c, r, Surface::Sunken, 4.f);
    if (top <= 0 || r.w < 4 || r.h < 4) return;
    const Rect in = r.Inset(2, 3, 2, 3);
    auto yOf = [&](float v) { return in.Bottom() - std::clamp(v / top, 0.f, 1.f) * in.h; };
    for (const float g : guides) {
        if (g > 0 && g < top) c.P().Line(in.x, yOf(g), in.Right(), yOf(g), theme::TextFaint.Alpha(0.5f), 1.f);
    }
    // (1 本の折れ線で: 点ごとの Line は 240 点で 2 本だと 480 回になり、デバッグの窓が重かった)
    std::vector<Vec2> points;
    auto series = [&](std::span<const float> v, ui::Color color) {
        if (v.size() < 2) return;
        const float step = in.w / static_cast<float>(v.size() - 1);
        points.clear();
        for (size_t i = 0; i < v.size(); ++i) points.push_back({in.x + step * static_cast<float>(i), yOf(v[i])});
        c.P().Polyline(points, color, 1.5f);
    };
    series(b, theme::Warn);
    series(a, theme::Accent);
}

int StackedBars(ui::Context& c, std::string_view idStr, const Rect& r, std::span<const BarColumn> columns, std::span<const ui::Color> colors,
                float top, std::span<const float> guides, int selected) {
    DrawSurface(c, r, Surface::Sunken, 4.f);
    if (columns.empty() || top <= 0 || r.w < 8 || r.h < 8) return -1;
    const auto b = c.ButtonBehavior(c.MakeId(idStr), r);
    auto& p = c.P();
    const Rect in = r.Inset(3, 3, 3, 3);
    const float step = in.w / static_cast<float>(columns.size());
    auto xOf = [&](size_t i) { return in.x + step * static_cast<float>(i); };
    for (size_t i = 0; i < columns.size(); ++i) {
        float y = in.Bottom();
        for (size_t k = 0; k < kBarParts && k < colors.size(); ++k) {
            const float h = std::min(columns[i].v[k] / top * in.h, y - in.y);
            if (h <= 0.25f) continue;
            p.FillRect({xOf(i), y - h, std::max(1.f, step - 1.f), h}, colors[k]);
            y -= h;
        }
    }
    for (const float g : guides) {
        if (g <= 0 || g >= top) continue;
        const float y = in.Bottom() - g / top * in.h;
        p.Line(in.x, y, in.Right(), y, theme::TextFaint.Alpha(0.6f), 1.f);
    }
    int hovered = -1;
    if (b.hovered) {
        hovered = std::clamp(static_cast<int>((c.In().mouseX - in.x) / step), 0, static_cast<int>(columns.size()) - 1);
        p.FillRect({xOf(static_cast<size_t>(hovered)), in.y, std::max(1.f, step - 1.f), in.h}, theme::Text.Alpha(0.12f));
    }
    if (selected >= 0 && static_cast<size_t>(selected) < columns.size()) {
        p.StrokeRect({xOf(static_cast<size_t>(selected)) - 0.5f, in.y, std::max(2.f, step), in.h}, theme::Text, 1.f);
    }
    return b.clicked ? hovered : -1;
}

float Legend(ui::Context& c, const Rect& r, std::span<const std::pair<ui::Color, std::wstring>> items) {
    auto& p = c.P();
    ui::TextStyle ts;
    ts.size = 11;
    ts.color = theme::TextDim;
    ts.v = ui::VAlign::Center;
    float x = r.x;
    for (const auto& [color, name] : items) {
        const float w = p.TextWidth(name, 11);
        if (x + 14 + w > r.Right()) break;
        p.FillRect({x, r.y + r.h * 0.5f - 4, 8, 8}, color);
        p.Text({x + 12, r.y, w + 2, r.h}, name, ts);
        x += 12 + w + 14;
    }
    return x - r.x;
}

bool TreeRow(ui::Context& c, std::string_view idStr, const Rect& r, int depth, bool hasChildren, bool open, ui::Color mark, std::wstring_view name,
             std::span<const std::wstring> columns, float columnW, bool header) {
    ui::Context::ButtonResult b;
    if (!header) b = c.ButtonBehavior(c.MakeId(idStr), r);
    if (b.hovered) DrawRow(c, r, {false, true, true, false});
    auto& p = c.P();
    ui::TextStyle ts;
    ts.size = 12;
    ts.color = header ? theme::TextDim : theme::Text;
    ts.v = ui::VAlign::Center;
    const float x = r.x + 4 + static_cast<float>(depth) * 14;
    if (hasChildren) DrawIcon(c, {x, r.y, 14, r.h}, open ? Icon::ChevronDown : Icon::ChevronRight, theme::TextDim);
    float textX = x + 16;
    if (mark.a > 0) {
        p.FillRect({textX, r.y + r.h * 0.5f - 4, 8, 8}, mark);
        textX += 12;
    }
    const float right = r.Right() - columnW * static_cast<float>(columns.size());
    p.Text({textX, r.y, std::max(0.f, right - textX - 4), r.h}, name, ts);
    ui::TextStyle num = ts;
    num.h = ui::HAlign::Right;
    for (size_t i = 0; i < columns.size(); ++i) p.Text({right + columnW * static_cast<float>(i), r.y, columnW - 6, r.h}, columns[i], num);
    return b.clicked;
}

int Timeline(ui::Context& c, const Rect& r, std::span<const TimeBlock> blocks, float total, std::span<const float> guides) {
    DrawSurface(c, r, Surface::Sunken, 4.f);
    if (total <= 0 || r.w < 8) return -1;
    auto& p = c.P();
    const Rect in = r.Inset(3, 3, 3, 3);
    const float scale = in.w / total;
    for (const float g : guides) {
        if (g > 0 && g < total) p.Line(in.x + g * scale, in.y, in.x + g * scale, in.Bottom(), theme::TextFaint.Alpha(0.4f), 1.f);
    }
    ui::TextStyle ts;
    ts.size = 11;
    ts.v = ui::VAlign::Center;
    int hovered = -1;
    p.PushClip(in);
    for (size_t i = 0; i < blocks.size(); ++i) {
        const TimeBlock& block = blocks[i];
        const float x = in.x + block.start * scale, w = std::max(1.f, block.length * scale - 1.f);
        const Rect box{x, in.y + static_cast<float>(block.lane) * kTimeLaneH, w, kTimeLaneH - 2};
        if (box.y > in.Bottom()) continue;
        p.FillRect(box, block.color);
        if (w > 30) {
            ts.color = theme::InkOn(block.color);
            p.PushClip(box);
            p.Text({box.x + 3, box.y, box.w - 4, box.h}, block.label, ts);
            p.PopClip();
        }
        if (c.IsHovered(box)) hovered = static_cast<int>(i);
    }
    p.PopClip();
    if (hovered >= 0) {
        const TimeBlock& h = blocks[static_cast<size_t>(hovered)];
        p.StrokeRect({in.x + h.start * scale, in.y + static_cast<float>(h.lane) * kTimeLaneH, std::max(1.f, h.length * scale - 1.f), kTimeLaneH - 2},
                     theme::Text, 1.f);
    }
    return hovered;
}

bool IconButton(ui::Context& c, std::string_view idStr, const Rect& r, Icon icon, bool enabled) {
    ui::Context::ButtonResult b;
    if (enabled) b = c.ButtonBehavior(c.MakeId(idStr), r);
    if (!b.hovered) KeepOrnamentOff(c, r);  // (箱を描かない間だけ)
    const bool down = b.held && b.hovered;
    if (b.hovered) DrawSurface(c, r, down ? Surface::Pressed : Surface::Hovered);
    DrawIcon(c, r, icon, !enabled ? theme::TextFaint : b.hovered ? theme::Text : theme::TextDim);
    return enabled && b.clicked;
}

bool IconToggle(ui::Context& c, std::string_view idStr, const Rect& r, Icon icon, bool on, bool enabled, std::wstring_view tooltip) {
    ui::Context::ButtonResult b;
    if (enabled) b = c.ButtonBehavior(c.MakeId(idStr), r);
    const bool down = b.held && b.hovered;
    if (on) {
        DrawSurface(c, r, down ? Surface::AccentPressed : b.hovered ? Surface::AccentHovered : Surface::Accent);
    } else {
        DrawSurface(c, r, down ? Surface::Pressed : b.hovered ? Surface::Hovered : Surface::Raised);
    }
    DrawIcon(c, r, icon, on ? theme::OnAccent() : !enabled ? theme::TextFaint : b.hovered ? theme::Text : theme::TextDim);
    if (b.hovered && !tooltip.empty()) Tooltip(c, tooltip);
    return enabled && b.clicked;
}

bool OutlineToggle(ui::Context& c, std::string_view idStr, const Rect& r, std::span<const Vec2> outline, bool on, std::wstring_view tooltip) {
    const ui::Context::ButtonResult b = c.ButtonBehavior(c.MakeId(idStr), r);
    const bool down = b.held && b.hovered;
    if (on) {
        DrawSurface(c, r, down ? Surface::AccentPressed : b.hovered ? Surface::AccentHovered : Surface::Accent);
    } else {
        DrawSurface(c, r, down ? Surface::Pressed : b.hovered ? Surface::Hovered : Surface::Raised);
    }
    const ui::Color col = on ? theme::OnAccent() : b.hovered ? theme::Text : theme::TextDim;
    const float side = std::round(std::min(r.w, r.h) * 0.56f);
    const float ox = r.x + (r.w - side) * 0.5f, oy = r.y + (r.h - side) * 0.5f;
    for (size_t i = 0; i < outline.size(); ++i) {
        const Vec2& a = outline[i];
        const Vec2& z = outline[(i + 1) % outline.size()];
        c.P().Line(ox + a.x * side, oy + a.y * side, ox + z.x * side, oy + z.y * side, col, 1.6f);
    }
    if (b.hovered && !tooltip.empty()) Tooltip(c, tooltip);
    return b.clicked;
}

ui::Context::ButtonResult ToolSquare(ui::Context& c, std::string_view idStr, const Rect& r, Icon icon, bool on,
                                     std::wstring_view tooltip) {
    const ui::Context::ButtonResult b = c.ButtonBehavior(c.MakeId(idStr), r);
    const bool down = b.held && b.hovered;
    if (on) {
        DrawSurface(c, r, down ? Surface::AccentPressed : b.hovered ? Surface::AccentHovered : Surface::Accent);
    } else {
        DrawSurface(c, r, down ? Surface::Pressed : b.hovered ? Surface::Hovered : Surface::Raised);
    }
    DrawIcon(c, r, icon, on ? theme::OnAccent() : b.hovered ? theme::Text : theme::TextDim, std::round(std::min(r.w, r.h) * 0.8f));
    if (b.hovered && !tooltip.empty()) Tooltip(c, tooltip);
    return b;
}

void DrawInsertLine(ui::Context& c, float x, float y, float width) { c.P().FillRect({x, y - 1, width, 2}, theme::Accent); }

void DrawRow(ui::Context& c, const Rect& r, RowLook look) {
    auto& p = c.P();
    const float radius = look.flat ? 0.f : 5.f;
    if (look.selected) {
        const theme::Gradient g = theme::Raised(look.focused ? theme::Selected : theme::Pressed);
        p.FillRoundRectGradient(r, radius, g.top, g.bottom);
        TopLight(p, r, radius, theme::Highlight());
        if (DrawThemeGlow(c, r, radius)) {
            // (テーマの光る枠: アクセントの棒の代わり)
        } else if (look.focused) {
            // アクセントの棒: 平らな行では端に、角の丸い行では内側に。
            const theme::Gradient a = theme::AccentOf(theme::Accent);
            const Rect bar = look.flat ? Rect{r.x, r.y, 3, r.h} : Rect{r.x, r.y + 4, 3, r.h - 8};
            p.FillRoundRectGradient(bar, look.flat ? 0.f : 1.5f, a.top, a.bottom);
        }
    } else if (look.hovered) {
        const theme::Gradient g = theme::Gentle(theme::Hover);
        p.FillRoundRectGradient(r, radius, g.top, g.bottom);
        DrawThemeGlow(c, r, radius);
    }
}

void DrawTile(ui::Context& c, const Rect& r, bool selected, bool hovered, bool focused) {
    auto& p = c.P();
    constexpr float kRadius = 6.f;
    if (selected) {
        const theme::Gradient g = theme::Raised(focused ? theme::Selected : theme::Pressed);
        p.FillRoundRectGradient(r, kRadius, g.top, g.bottom);
        TopLight(p, r, kRadius, theme::Highlight());
        if (!DrawThemeGlow(c, r, kRadius) && focused) p.StrokeRoundRect(r.Inset(0.5f), kRadius, theme::Accent.Alpha(0.8f), 1.f);
    } else if (hovered) {
        const theme::Gradient g = theme::Gentle(theme::Hover);
        p.FillRoundRectGradient(r, kRadius, g.top, g.bottom);
        DrawThemeGlow(c, r, kRadius);
    }
}

void DragTag(ui::Context& c, std::wstring text, bool inside) {
    c.AddOverlay([&c, tag = std::move(text), inside] {
        // (フレームの終わりに: あとに描く参照フィールドが、受け取るかどうかを答えてから)
        const bool ok = TakeDragAccepted() || inside;
        auto& pp = c.P();
        const float wdt = std::min(260.f, pp.TextWidth(tag, 12) + 20);
        const Rect r{c.In().mouseX + 14, c.In().mouseY + 10, wdt, 24};
        DrawSurface(c, r, Surface::Popup, 5.f);
        if (ok) pp.StrokeRoundRect(r, 5, theme::Accent);
        ui::TextStyle s;
        s.size = 12;
        s.color = ok ? theme::Text : theme::TextDim;
        pp.Text(r.Inset(10, 0, 10, 0), tag, s);
    });
}

ui::Context::ButtonResult Selectable(ui::Context& c, std::string_view idStr, const Rect& r, bool selected, bool flat) {
    const auto b = c.ButtonBehavior(c.MakeId(idStr), r);
    if (b.hovered) c.SetCursor(ui::Cursor::Hand);
    RowLook look;
    look.selected = selected;
    look.hovered = b.hovered;
    look.flat = flat;
    DrawRow(c, r, look);
    return b;
}

namespace {
// パレット自身の色で描いた小さなエディターのウィンドウ (使用中のパレットではない): タイトルバー、
// 選んだ項目のあるサイドバー、文字の行とアクセントのボタンのあるパネル。
void ThemePreview(ui::Painter& p, const Rect& r, const theme::Palette& k) {
    constexpr float R = 5.f, barH = 12.f;
    p.FillRoundRect(r, R, k.bg);
    p.FillRoundRectGradient({r.x, r.y, r.w, barH}, ui::Corners{R, R, 0, 0}, k.sidebar, k.sidebar);
    const float sideW = std::round(r.w * 0.26f);
    const Rect side{r.x, r.y + barH, sideW, r.h - barH};
    p.FillRoundRectGradient(side, ui::Corners{0, 0, 0, R}, k.sidebar, k.sidebar);
    float sy = side.y + 10;
    for (int i = 0; i < 3; ++i) {
        const Rect item{side.x + 6, sy, side.w - 12, 9};
        if (i == 1) {
            p.FillRoundRect(item, 2, k.selected);
            p.FillRect({item.x, item.y, 2, item.h}, k.accent);
        }
        p.FillRoundRect({item.x + 5, item.y + 3, (item.w - 10) * (i == 1 ? 0.8f : 0.6f), 3}, 1.5f, i == 1 ? k.text : k.textDim);
        sy += 15;
    }
    const Rect panel{side.Right() + 8, r.y + barH + 8, r.Right() - side.Right() - 16, r.h - barH - 16};
    if (panel.w <= 0 || panel.h <= 0) return;
    p.FillRoundRect(panel, 4, k.panel);
    p.StrokeRoundRect(panel, 4, k.border);
    p.FillRoundRect({panel.x + 8, panel.y + 9, panel.w * 0.55f, 4}, 2, k.text);
    p.FillRoundRect({panel.x + 8, panel.y + 19, panel.w * 0.42f, 3}, 1.5f, k.textDim);
    p.FillRoundRect({panel.x + 8, panel.y + 27, panel.w * 0.34f, 3}, 1.5f, k.textFaint);
    p.FillRoundRect({panel.x + 8, panel.Bottom() - 18, std::min(44.f, panel.w - 16), 11}, 3, k.accent);
}
}  // namespace

ui::Context::ButtonResult ThemeCard(ui::Context& c, std::string_view idStr, const Rect& r, std::span<const ThemeSlice> slices,
                                    std::wstring_view name, bool selected) {
    auto& p = c.P();
    const auto b = c.ButtonBehavior(c.MakeId(idStr), r);
    if (b.hovered) c.SetCursor(ui::Cursor::Hand);
    DrawSurface(c, r, b.hovered && !selected ? Surface::Hovered : Surface::Panel, 8.f);
    const Rect pr{r.x + 10, r.y + 10, r.w - 20, r.h - 20 - 30};
    // 同じ小さなウィンドウを、区切りごとにその色で (縦に等しく分けた所だけ見せる)。
    const size_t n = std::max<size_t>(slices.size(), 1);
    for (size_t i = 0; i < slices.size(); ++i) {
        const theme::Palette& k = slices[i].palette ? *slices[i].palette : theme::kDark;
        const float x0 = std::round(pr.x + pr.w * static_cast<float>(i) / static_cast<float>(n));
        const float x1 = std::round(pr.x + pr.w * static_cast<float>(i + 1) / static_cast<float>(n));
        const Rect strip{x0, pr.y, x1 - x0, pr.h};
        if (n > 1) p.PushClip(strip);
        ThemePreview(p, pr, k);
        if (!slices[i].label.empty()) {
            ui::TextStyle ls;
            ls.size = 11;
            ls.bold = true;
            ls.color = k.text;
            ls.h = ui::HAlign::Center;
            p.Text({strip.x, pr.Bottom() - 17, strip.w, 14}, slices[i].label, ls);
        }
        if (n > 1) p.PopClip();
        if (i > 0 && slices[i].line) p.FillRect({x0 - 0.5f, pr.y, 1.f, pr.h}, theme::Border);  // (区切りの線)
    }
    ui::TextStyle ts;
    ts.size = 13;
    ts.bold = selected;
    ts.color = theme::Text;
    const Rect label{r.x + 12, r.Bottom() - 34, r.w - 24 - 20, 28};
    p.Text(label, name, ts);
    if (selected) {
        DrawIcon(c, {r.Right() - 12 - 16, label.y + 6, 16, 16}, Icon::Check, theme::Accent);
        if (!DrawThemeGlow(c, r.Inset(-1), 9.f)) p.StrokeRoundRect(r.Inset(-1), 9.f, theme::Accent, 2.f);
    }
    return b;
}

bool NavItem(ui::Context& c, std::string_view idStr, const Rect& r, std::wstring_view label, bool selected) {
    const auto b = Selectable(c, idStr, r, selected, true);
    ui::TextStyle ts;
    ts.size = 15;
    ts.bold = selected;
    ts.color = selected || b.hovered ? theme::Text : theme::TextDim;
    c.P().Text(r.Inset(24, 0, 12, 0), label, ts);
    return b.clicked;
}

void DrawTab(ui::Context& c, const Rect& r, bool selected, bool hovered) {
    auto& p = c.P();
    if (!selected && !hovered) KeepOrnamentOff(c, r);  // (箱を描かない間だけ)
    if (selected) {
        const theme::Gradient g = theme::Raised(theme::PanelHeader);
        p.FillRoundRectGradient(r, theme::Radius, g.top, g.bottom);
        TopLight(p, r, theme::Radius, theme::Highlight());
        if (!DrawThemeGlow(c, r, theme::Radius)) {
            const theme::Gradient a = theme::AccentOf(theme::Accent);
            p.FillRoundRectGradient({r.x + 8, r.Bottom() - 2.5f, r.w - 16, 2.5f}, 1.25f, a.top, a.bottom);
        }
    } else if (hovered) {
        const theme::Gradient g = theme::Gentle(theme::Hover);
        p.FillRoundRectGradient(r, theme::Radius, g.top, g.bottom);
        DrawThemeGlow(c, r, theme::Radius);
    }
}

bool CollapsingHeader(ui::Context& c, std::string_view idStr, const Rect& r, std::wstring_view title, bool& open, float reserveRight) {
    const Rect hit{r.x, r.y, r.w - reserveRight, r.h};
    const auto b = c.ButtonBehavior(c.MakeId(idStr), hit);
    DrawSurface(c, r, b.held && b.hovered ? Surface::Pressed : b.hovered ? Surface::Hovered : Surface::Raised, 5.f);
    DrawIcon(c, {r.x + 4, r.y, 18, r.h}, open ? Icon::ChevronDown : Icon::ChevronRight, b.hovered ? theme::Text : theme::TextDim);
    ui::TextStyle ts;
    ts.size = 13;
    ts.bold = true;
    ts.color = theme::Text;
    c.P().Text({r.x + 26, r.y, r.w - 26 - reserveRight - 6, r.h}, title, ts);
    if (b.clicked) {
        open = !open;
        return true;
    }
    return false;
}

ui::Context::ButtonResult ComboBox(ui::Context& c, std::string_view idStr, const Rect& r, std::wstring_view text, bool enabled,
                                   std::optional<Icon> icon) {
    ui::Context::ButtonResult b;
    if (enabled) b = c.ButtonBehavior(c.MakeId(idStr), r);
    DrawSurface(c, r, b.hovered ? Surface::Hovered : Surface::Raised);
    ui::TextStyle ts;
    ts.size = theme::FontSize;
    ts.color = enabled ? theme::Text : theme::TextFaint;
    float left = 8;
    if (icon) {
        DrawIcon(c, {r.x + 5, r.y, 18, r.h}, *icon, *icon == Icon::Folder ? theme::Folder : theme::TextDim);
        left = 26;
    }
    c.P().Text(r.Inset(left, 0, 24, 0), text, ts);
    DrawIcon(c, {r.Right() - 22, r.y, 18, r.h}, Icon::ChevronDown, b.hovered ? theme::Text : theme::TextDim);
    return b;
}

void Separator(ui::Context& c, float x, float y, float width) { c.P().FillRect({x, y, width, 1}, theme::Border); }
void VSeparator(ui::Context& c, float x, float y, float height) { c.P().FillRect({x, y, 1, height}, theme::Border); }

void DrawSwatch(ui::Context& c, const Rect& r, ui::Color color) {
    c.P().FillRoundRect(r, 4, color);
    c.P().StrokeRoundRect(r, 4, theme::Border);
}

void DrawChecker(ui::Context& c, const Rect& r, float cell) { c.P().FillChecker(r, theme::CheckerLight(), theme::CheckerDark(), cell); }

void DrawAlphaSwatch(ui::Context& c, const Rect& r, ui::Color color) {
    c.PushClip(r);
    DrawChecker(c, r, std::max(3.f, std::min(r.w, r.h) / 4.f));
    c.P().FillRect(r, color);
    c.PopClip();
    c.P().StrokeRoundRect(r, 2, theme::Border);
}

ui::Context::ButtonResult SwatchButton(ui::Context& c, std::string_view idStr, const Rect& r, ui::Color color, bool on, std::wstring_view tooltip) {
    const ui::Context::ButtonResult b = c.ButtonBehavior(c.MakeId(idStr), r);
    DrawAlphaSwatch(c, r.Inset(3, 3, 3, 3), color);
    if (on) {
        c.P().StrokeRoundRect(r, 4, theme::Accent, 2.f);
    } else if (b.hovered) {
        c.P().StrokeRoundRect(r, 4, theme::TextDim);
    }
    if (b.hovered && !tooltip.empty()) Tooltip(c, tooltip);
    return b;
}

bool ColorPicker(ui::Context& c, std::string_view idStr, const Rect& r, float& h, float& s, float& v, float& a) {
    auto& p = c.P();
    constexpr float kBar = 16, kGap = 8;
    const float side = std::max(8.f, std::min(r.h, r.w - 2 * (kBar + kGap)));
    const Rect sq{r.x, r.y, side, side};
    const Rect hueBar{sq.Right() + kGap, r.y, kBar, side};
    const Rect alphaBar{hueBar.Right() + kGap, r.y, kBar, side};
    auto rgb = [](float hh, float ss, float vv, float aa) {
        float cr, cg, cb;
        paint::HsvToRgb({hh, ss, vv}, cr, cg, cb);
        return ui::Color{cr, cg, cb, aa};
    };
    bool changed = false;
    const ui::Input& in = c.In();
    c.PushId(idStr);
    // 彩度と明るさの四角: 縦の細い帯ごとに、上 (その彩度の明るい色) から下 (黒) へ。
    {
        const auto b = c.ButtonBehavior(c.MakeId("sv"), sq);
        if (b.held) {
            const float ns = std::clamp((in.mouseX - sq.x) / sq.w, 0.f, 1.f), nv = 1.f - std::clamp((in.mouseY - sq.y) / sq.h, 0.f, 1.f);
            changed |= ns != s || nv != v;
            s = ns, v = nv;
        }
        constexpr int kStrips = 32;
        for (int i = 0; i < kStrips; ++i) {
            const float x0 = sq.x + sq.w * i / kStrips, x1 = sq.x + sq.w * (i + 1) / kStrips;
            p.FillRectGradient({x0, sq.y, x1 - x0 + 0.5f, sq.h}, rgb(h, (i + 0.5f) / kStrips, 1, 1), ui::Color{0, 0, 0, 1});
        }
        p.StrokeRect(sq, theme::Border);
        const float mx = sq.x + s * sq.w, my = sq.y + (1 - v) * sq.h;
        p.FillCircle(mx, my, 6, theme::PickerMarkEdge());
        p.FillCircle(mx, my, 5, theme::PickerMark());
        p.FillCircle(mx, my, 3.5f, rgb(h, s, v, 1));
    }
    auto barMark = [&](const Rect& bar, float t) {
        const float y = bar.y + t * bar.h;
        p.FillRect({bar.x - 2, y - 2, bar.w + 4, 4}, theme::PickerMarkEdge());
        p.FillRect({bar.x - 1, y - 1, bar.w + 2, 2}, theme::PickerMark());
    };
    // 色相の帯: 上から 赤 → 黄 → 緑 → 水色 → 青 → 紫 → 赤。
    {
        const auto b = c.ButtonBehavior(c.MakeId("hue"), hueBar);
        if (b.held) {
            const float nh = std::clamp((in.mouseY - hueBar.y) / hueBar.h, 0.f, 0.9999f);
            changed |= nh != h;
            h = nh;
        }
        for (int k = 0; k < 6; ++k) {
            const float y0 = hueBar.y + hueBar.h * k / 6, y1 = hueBar.y + hueBar.h * (k + 1) / 6;
            p.FillRectGradient({hueBar.x, y0, hueBar.w, y1 - y0 + 0.5f}, rgb(k / 6.f, 1, 1, 1), rgb((k + 1) / 6.f, 1, 1, 1));
        }
        p.StrokeRect(hueBar, theme::Border);
        barMark(hueBar, h);
    }
    // 透明度の帯: 上が不透明、下が透明 (後ろに市松)。
    {
        const auto b = c.ButtonBehavior(c.MakeId("alpha"), alphaBar);
        if (b.held) {
            const float na = 1.f - std::clamp((in.mouseY - alphaBar.y) / alphaBar.h, 0.f, 1.f);
            changed |= na != a;
            a = na;
        }
        c.PushClip(alphaBar);
        DrawChecker(c, alphaBar, kBar / 2);
        p.FillRectGradient(alphaBar, rgb(h, s, v, 1), rgb(h, s, v, 0));
        c.PopClip();
        p.StrokeRect(alphaBar, theme::Border);
        barMark(alphaBar, 1 - a);
    }
    c.PopId();
    if (changed) c.RequestRedraw();
    return changed;
}

void DrawMapPaint(ui::Context& c, const Rect& r, ui::Color color) {
    if (r.w <= 0 || r.h <= 0) return;
    c.P().FillRect(r, color.Alpha(theme::MapPaintAlpha()));
}

void DrawMapGrid(ui::Context& c, const Rect& area, float x0, float y0, float step) {
    if (!(step >= 2.f) || area.w <= 0 || area.h <= 0) return;
    const ui::Color col = theme::SceneGrid();
    for (float x = x0 + std::ceil((area.x - x0) / step) * step; x <= area.Right(); x += step) c.P().Line(x, area.y, x, area.Bottom(), col);
    for (float y = y0 + std::ceil((area.y - y0) / step) * step; y <= area.Bottom(); y += step) c.P().Line(area.x, y, area.Right(), y, col);
}

void DrawMapLine(ui::Context& c, float x1, float y1, float x2, float y2, ui::Color color) { c.P().Line(x1, y1, x2, y2, color, 1.5f); }

void DrawCanvasBack(ui::Context& c, const Rect& r) { c.P().FillRect(r, theme::CanvasBackground()); }

void DrawCanvasPicture(ui::Context& c, const Rect& r, ID2D1Bitmap* bitmap, bool crisp, bool flipH, bool flipV) {
    auto& p = c.P();
    DrawChecker(c, r, 8.f);
    if (bitmap) {
        ID2D1DeviceContext* dc = p.DC();
        D2D1_MATRIX_3X2_F old{};
        dc->GetTransform(&old);
        if (flipH || flipV) {
            const D2D1::Matrix3x2F flip =
                D2D1::Matrix3x2F::Scale(flipH ? -1.f : 1.f, flipV ? -1.f : 1.f, D2D1::Point2F(r.x + r.w * 0.5f, r.y + r.h * 0.5f));
            dc->SetTransform(flip * *D2D1::Matrix3x2F::ReinterpretBaseType(&old));
        }
        if (crisp) {
            p.ImageCrisp(bitmap, r);
        } else {
            p.Image(bitmap, r);
        }
        dc->SetTransform(old);
    }
    p.StrokeRect(r, theme::CanvasEdge(), 1.f);
}

float PressurePad(ui::Context& c, const Rect& r, PressurePadState& st, const std::function<float(float)>& radius) {
    auto& p = c.P();
    DrawSurface(c, r, Surface::Sunken, 4.f);
    const ui::Input& in = c.In();
    float now = -1.f;
    if (c.MousePressed() && c.IsHovered(r)) {
        st.drawing = true;
        st.strokes.emplace_back();
        if (st.strokes.size() > 60) st.strokes.erase(st.strokes.begin());  // (古い線から忘れる)
    }
    if (st.drawing) {
        auto& stroke = st.strokes.back();
        bool any = false;
        for (const ui::PenSample& s : in.pen) {
            if (!s.down) continue;
            stroke.push_back({s.x - r.x, s.y - r.y, s.pressure});
            if (s.source == ui::PenSource::Pen) now = s.pressure;
            any = true;
        }
        if (!any && in.down[0]) stroke.push_back({in.mouseX - r.x, in.mouseY - r.y, 1.f});
        if (!in.down[0]) st.drawing = false;
        c.RequestRedraw();
    }
    c.PushClip(r.Inset(1));
    for (const auto& stroke : st.strokes) {
        for (size_t i = 0; i < stroke.size(); ++i) {
            const auto& b = stroke[i];
            const auto& a = i > 0 ? stroke[i - 1] : b;
            const float ra = std::max(radius ? radius(a.pressure) : 2.f, 0.3f), rb = std::max(radius ? radius(b.pressure) : 2.f, 0.3f);
            const float len = std::hypot(b.x - a.x, b.y - a.y);
            const int n = std::clamp(static_cast<int>(len / std::max(0.5f, std::min(ra, rb) * 0.35f)), 1, 200);
            for (int k = i > 0 ? 1 : 0; k <= n; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(n);
                p.FillCircle(r.x + a.x + (b.x - a.x) * t, r.y + a.y + (b.y - a.y) * t, ra + (rb - ra) * t, theme::Text);
            }
        }
    }
    c.PopClip();
    return now;
}

void DrawBrushCursor(ui::Context& c, float cx, float cy, float radius) {
    auto& p = c.P();
    const float r = std::max(radius, 1.f);
    const Rect box{cx - r, cy - r, 2 * r, 2 * r};
    p.StrokeRoundRect(box, r, theme::PickerMarkEdge(), 3.f);
    p.StrokeRoundRect(box, r, theme::PickerMark(), 1.2f);
    if (r < 4.f) {  // (小さい筆: 輪だけでは見えないので十字も)
        for (const float s : {-1.f, 1.f}) {
            p.Line(cx + s * (r + 2), cy, cx + s * (r + 7), cy, theme::PickerMarkEdge(), 3.f);
            p.Line(cx, cy + s * (r + 2), cx, cy + s * (r + 7), theme::PickerMarkEdge(), 3.f);
            p.Line(cx + s * (r + 2), cy, cx + s * (r + 7), cy, theme::PickerMark(), 1.2f);
            p.Line(cx, cy + s * (r + 2), cx, cy + s * (r + 7), theme::PickerMark(), 1.2f);
        }
    }
}

void DrawStringGuide(ui::Context& c, float bx, float by, float px, float py) {
    auto& p = c.P();
    p.Line(bx, by, px, py, theme::PickerMarkEdge(), 3.f);
    p.Line(bx, by, px, py, theme::PickerMark(), 1.2f);
    p.FillCircle(px, py, 3.5f, theme::PickerMarkEdge());
    p.FillCircle(px, py, 2.f, theme::PickerMark());
}

void DrawGradientHandles(ui::Context& c, float x0, float y0, float x1, float y1, int hot) {
    auto& p = c.P();
    p.Line(x0, y0, x1, y1, theme::PickerMarkEdge(), 3.f);
    p.Line(x0, y0, x1, y1, theme::PickerMark(), 1.2f);
    const float xs[2] = {x0, x1}, ys[2] = {y0, y1};
    for (int i = 0; i < 2; ++i) {
        const float r = hot == i ? 7.f : 5.5f;
        p.FillCircle(xs[i], ys[i], r + 1.5f, theme::PickerMarkEdge());
        p.FillCircle(xs[i], ys[i], r, i == 0 ? theme::PickerMark() : theme::Accent);
    }
}

void DrawMarchingAnts(ui::Context& c, std::span<const float> segments, float phase) {
    auto& p = c.P();
    constexpr float kDash = 4.f;
    for (size_t i = 0; i + 3 < segments.size(); i += 4) {
        const float x0 = segments[i], y0 = segments[i + 1], x1 = segments[i + 2], y1 = segments[i + 3];
        p.Line(x0, y0, x1, y1, theme::PickerMarkEdge(), 1.f);
        const float len = std::hypot(x1 - x0, y1 - y0);
        if (len <= 0) continue;
        const float dx = (x1 - x0) / len, dy = (y1 - y0) / len;
        // 点線の模様は線の始めの位置 (x + y) で決める: つながった線分どうしで模様が続く。
        float m = std::fmod(x0 + y0 + phase, 2 * kDash);
        if (m < 0) m += 2 * kDash;
        float t = -m;
        for (; t < len; t += 2 * kDash) {
            const float a = std::max(t, 0.f), b = std::min(t + kDash, len);
            if (b > a) p.Line(x0 + dx * a, y0 + dy * a, x0 + dx * b, y0 + dy * b, theme::PickerMark(), 1.f);
        }
    }
}

void DrawTransformBox(ui::Context& c, std::span<const Vec2> corners, int hot) {
    if (corners.size() < 4) return;
    auto& p = c.P();
    for (int i = 0; i < 4; ++i) {
        const Vec2 a = corners[static_cast<size_t>(i)], b = corners[static_cast<size_t>((i + 1) % 4)];
        p.Line(a.x, a.y, b.x, b.y, theme::PickerMarkEdge(), 3.f);
        p.Line(a.x, a.y, b.x, b.y, theme::PickerMark(), 1.f);
    }
    Vec2 handles[8];
    for (int i = 0; i < 4; ++i) {
        const Vec2 a = corners[static_cast<size_t>(i)], b = corners[static_cast<size_t>((i + 1) % 4)];
        handles[i] = a;
        handles[4 + i] = {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
    }
    for (int i = 0; i < 8; ++i) {
        const float s = hot == i ? 6.f : 4.5f;
        p.FillRect({handles[i].x - s - 1, handles[i].y - s - 1, 2 * s + 2, 2 * s + 2}, theme::PickerMarkEdge());
        p.FillRect({handles[i].x - s, handles[i].y - s, 2 * s, 2 * s}, hot == i ? theme::Accent : theme::PickerMark());
    }
}

void GradientBar(ui::Context& c, const Rect& r, std::span<const GradientBarStop> stops) {
    auto& p = c.P();
    DrawSurface(c, r, Surface::Sunken);
    if (stops.empty()) return;
    std::vector<GradientBarStop> s(stops.begin(), stops.end());
    std::stable_sort(s.begin(), s.end(), [](const GradientBarStop& a, const GradientBarStop& b) { return a.pos < b.pos; });
    auto at = [&](float t) {
        if (t <= s.front().pos) return s.front().color;
        if (t >= s.back().pos) return s.back().color;
        size_t i = 1;
        while (i < s.size() && s[i].pos < t) ++i;
        const float span = std::max(s[i].pos - s[i - 1].pos, 1e-6f), u = (t - s[i - 1].pos) / span;
        const Color& a = s[i - 1].color;
        const Color& b = s[i].color;
        return Color{a.r + (b.r - a.r) * u, a.g + (b.g - a.g) * u, a.b + (b.b - a.b) * u, a.a + (b.a - a.a) * u};
    };
    const Rect in = r.Inset(2);
    constexpr int kSlices = 64;
    for (int i = 0; i < kSlices; ++i) {
        const float x0 = in.x + in.w * static_cast<float>(i) / kSlices, x1 = in.x + in.w * static_cast<float>(i + 1) / kSlices;
        const Color col = at((static_cast<float>(i) + 0.5f) / kSlices);
        p.FillRect({x0, in.y, x1 - x0 + 0.5f, in.h}, ui::Color{col.r, col.g, col.b, col.a});
    }
}

void DrawMapBrush(ui::Context& c, float cx, float cy, float radius, bool erase) {
    const ui::Color col = erase ? theme::Danger : theme::Accent;
    const float r = std::max(radius, 2.f);
    constexpr int kSegments = 48;
    for (int i = 0; i < kSegments; ++i) {
        const float a0 = 6.2831853f * static_cast<float>(i) / kSegments, a1 = 6.2831853f * static_cast<float>(i + 1) / kSegments;
        c.P().Line(cx + std::cos(a0) * r, cy + std::sin(a0) * r, cx + std::cos(a1) * r, cy + std::sin(a1) * r, col, 1.5f);
    }
    c.P().FillCircle(cx, cy, 1.5f, col);
}

void DrawMapHeat(ui::Context& c, const Rect& r, ui::Color color, float strength) {
    if (r.w <= 0 || r.h <= 0 || !(strength > 0)) return;
    c.P().FillRect(r, color.Alpha(theme::MapHeatAlpha() * std::min(strength, 1.f)));
}

void DrawMapLegend(ui::Context& c, const Rect& r, std::wstring_view title, ui::Color (*ramp)(float), std::wstring_view low, std::wstring_view high) {
    if (!ramp || r.w < 40 || r.h < 40) return;
    c.P().FillRoundRect(r, 6, theme::Panel.Alpha(0.92f));
    c.P().StrokeRoundRect(r, 6, theme::Border);
    ui::TextStyle ts;
    ts.size = 11;
    ts.color = theme::Text;
    c.P().Text({r.x + 8, r.y + 4, r.w - 16, 16}, title, ts);
    const Rect bar{r.x + 8, r.y + 22, r.w - 16, 10};
    constexpr int kSteps = 32;
    for (int i = 0; i < kSteps; ++i) {
        const float x0 = bar.x + bar.w * static_cast<float>(i) / kSteps, x1 = bar.x + bar.w * static_cast<float>(i + 1) / kSteps;
        c.P().FillRect({x0, bar.y, x1 - x0 + 0.5f, bar.h}, ramp((static_cast<float>(i) + 0.5f) / kSteps));
    }
    c.P().StrokeRect(bar, theme::Border);
    ts.color = theme::TextDim;
    c.P().Text({bar.x, bar.Bottom() + 2, bar.w, 14}, low, ts);
    ts.h = ui::HAlign::Right;
    c.P().Text({bar.x, bar.Bottom() + 2, bar.w, 14}, high, ts);
}

void DrawMapShape(ui::Context& c, std::span<const Vec2> pts, bool closed, ui::Color fill, bool selected, int hot, const Vec2* tail) {
    if (pts.empty()) return;
    if (closed && pts.size() >= 3 && fill.a > 0) {
        ui::Path path;
        path.Begin(pts[0]);
        for (size_t i = 1; i < pts.size(); ++i) path.Line(pts[i]);
        c.P().FillPath(path, fill.Alpha(fill.a * 0.35f));
    }
    const ui::Color line = selected ? theme::MapShapeSelected() : theme::MapShape();
    const float width = selected ? 2.f : 1.5f;
    for (size_t i = 0; i + 1 < pts.size(); ++i) c.P().Line(pts[i].x, pts[i].y, pts[i + 1].x, pts[i + 1].y, line, width);
    if (closed && pts.size() >= 3) c.P().Line(pts.back().x, pts.back().y, pts[0].x, pts[0].y, line, width);
    if (tail) c.P().Line(pts.back().x, pts.back().y, tail->x, tail->y, line.Alpha(0.6f), 1.f);
    if (!selected && closed) return;
    for (size_t i = 0; i < pts.size(); ++i) {
        const float s = static_cast<int>(i) == hot ? 5.f : 3.5f;
        c.P().FillRect({pts[i].x - s, pts[i].y - s, 2 * s, 2 * s}, theme::Panel);
        c.P().StrokeRect({pts[i].x - s, pts[i].y - s, 2 * s, 2 * s}, line, 1.5f);
    }
}

PlotResult BlendPlot(ui::Context& c, std::string_view idStr, const Rect& r, std::span<const PlotPoint> points, bool twoD, Vec2& marker,
                     bool markerEditable) {
    PlotResult out;
    auto& p = c.P();
    DrawSurface(c, r, Surface::Sunken);
    const Rect area = r.Inset(14);
    if (area.w < 20 || area.h < 10) return out;
    // 範囲: 点と印が入るように (少し余白)。
    float lx = marker.x, hx = marker.x, ly = marker.y, hy = marker.y;
    for (const PlotPoint& pt : points) {
        lx = std::min(lx, pt.at.x), hx = std::max(hx, pt.at.x), ly = std::min(ly, pt.at.y), hy = std::max(hy, pt.at.y);
    }
    // ドラッグしている間は範囲を止める (点がカーソルから逃げない)。
    struct Frame {
        float lx, hx, ly, hy;
    };
    // 鍵は ID スタック込み (図が 2 つ以上あっても別々)。止めるのは、この図の点か印を押している間だけ。
    static std::unordered_map<ui::Id, Frame> frozen;
    const std::string key(idStr);
    const ui::Id frameKey = c.MakeId(key);
    bool ownHeld = false;
    if (c.Active() != 0 && c.In().down[0]) {
        ownHeld = c.Active() == c.MakeId(key + "#marker");
        for (size_t i = 0; i < points.size() && !ownHeld; ++i) ownHeld = c.Active() == c.MakeId(key + "#p" + std::to_string(i));
    }
    if (ownHeld && frozen.contains(frameKey)) {
        const Frame& f = frozen[frameKey];
        lx = f.lx, hx = f.hx, ly = f.ly, hy = f.hy;
    } else {
        const float padX = std::max((hx - lx) * 0.12f, 0.5f), padY = std::max((hy - ly) * 0.12f, 0.5f);
        lx -= padX, hx += padX, ly -= padY, hy += padY;
        frozen[frameKey] = {lx, hx, ly, hy};
    }
    const float midY = area.y + area.h * 0.5f;
    auto toScreen = [&](Vec2 v) {
        const float sx = area.x + (v.x - lx) / (hx - lx) * area.w;
        const float sy = twoD ? area.Bottom() - (v.y - ly) / (hy - ly) * area.h : midY;
        return Vec2{sx, sy};
    };
    auto toValue = [&](float sx, float sy) {
        const float vx = lx + (sx - area.x) / area.w * (hx - lx);
        const float vy = twoD ? ly + (area.Bottom() - sy) / area.h * (hy - ly) : 0.f;
        return Vec2{vx, vy};
    };
    // 軸。
    if (twoD) {
        const Vec2 o = toScreen({0, 0});
        if (o.x >= area.x && o.x <= area.Right()) p.Line(o.x, area.y, o.x, area.Bottom(), theme::Border);
        if (o.y >= area.y && o.y <= area.Bottom()) p.Line(area.x, o.y, area.Right(), o.y, theme::Border);
    } else {
        p.Line(area.x, midY, area.Right(), midY, theme::BorderHover, 1.5f);
    }
    ui::TextStyle ts;
    ts.size = 11;
    ts.color = theme::Text;
    // 点 (重みの大きいものほど大きく、アクセントの色)。
    for (size_t i = 0; i < points.size(); ++i) {
        const PlotPoint& pt = points[i];
        const Vec2 s = toScreen(pt.at);
        const float rad = 5.f + 4.f * std::clamp(pt.weight, 0.f, 1.f);
        const Rect hit{s.x - 9, s.y - 9, 18, 18};
        const ui::Id pointId = c.MakeId(key + "#p" + std::to_string(i));
        const bool wasActive = c.Active() == pointId;
        const auto b = c.ButtonBehavior(pointId, hit);
        if (b.hovered || b.held) c.SetCursor(ui::Cursor::Hand);
        if (b.held) {
            Vec2 v = toValue(std::clamp(c.In().mouseX, area.x, area.Right()), std::clamp(c.In().mouseY, area.y, area.Bottom()));
            if (!twoD) v.y = pt.at.y;
            out.dragged = static_cast<int>(i);
            out.to = v;
        }
        // (点の当たりの外で離しても「離した」: 枠の端まで引くと、カーソルは点の上に居ない)
        if (b.clicked || (wasActive && c.In().released[0])) out.released = true;
        const ui::Color fill = pt.weight > 0.001f ? theme::Accent : theme::TextDim;
        p.FillCircle(s.x, s.y, rad, b.held || b.hovered ? theme::Text : fill);
        const float lw = std::min(120.f, p.TextWidth(pt.label, 11) + 4);
        p.Text({s.x - lw * 0.5f, twoD ? s.y + rad + 1 : midY + 10, lw, 14}, pt.label, ts);
    }
    // 試す印。
    const Vec2 m = toScreen(marker);
    // 1 次元の ▼ (上の辺 triTop から先 triTip まで)。当たりは絵に合わせ、点の当たり (midY ± 9) とは重ねない。
    const float triTop = midY - 18, triTip = midY - 8;
    const Rect mh = twoD ? Rect{m.x - 9, m.y - 9, 18, 18} : Rect{m.x - 9, triTop - 6, 18, midY - 9 - (triTop - 6)};
    if (markerEditable) {
        const auto b = c.ButtonBehavior(c.MakeId(key + "#marker"), mh);
        if (b.hovered || b.held) c.SetCursor(ui::Cursor::Hand);
        if (b.held) {
            Vec2 v = toValue(std::clamp(c.In().mouseX, area.x, area.Right()), std::clamp(c.In().mouseY, area.y, area.Bottom()));
            if (!twoD) v.y = marker.y;
            marker = v;
            out.markerMoved = true;
        }
    }
    if (twoD) {
        p.Line(m.x - 7, m.y, m.x + 7, m.y, theme::Accent, 2.f);
        p.Line(m.x, m.y - 7, m.x, m.y + 7, theme::Accent, 2.f);
    } else {
        ui::Path tri;
        tri.Begin({m.x - 6, triTop});
        tri.Line({m.x + 6, triTop});
        tri.Line({m.x, triTip});
        p.FillPath(tri, theme::Accent);
    }
    return out;
}

void DrawMapFill(ui::Context& c, std::span<const Vec2> pts, ui::Color color) {
    if (pts.size() < 3) return;
    ui::Path path;
    path.Begin(pts[0]);
    for (size_t i = 1; i < pts.size(); ++i) path.Line(pts[i]);
    c.P().FillPath(path, color.Alpha(theme::MapNavFillAlpha()));
}

void DrawMapRoute(ui::Context& c, std::span<const Vec2> pts) {
    if (pts.empty()) return;
    const ui::Color col = theme::NavRoute();
    for (size_t i = 0; i + 1 < pts.size(); ++i) c.P().Line(pts[i].x, pts[i].y, pts[i + 1].x, pts[i + 1].y, col, 3.f);
    for (size_t i = 1; i + 1 < pts.size(); ++i) c.P().FillCircle(pts[i].x, pts[i].y, 2.5f, col);
    for (const Vec2& end : {pts.front(), pts.back()}) {
        c.P().FillCircle(end.x, end.y, 6.f, theme::Panel);
        c.P().FillCircle(end.x, end.y, 4.5f, col);
    }
}

void DrawMapAgent(ui::Context& c, float x, float y, float radius, float dx, float dy) {
    const ui::Color col = theme::SceneNavAgent();
    const float r = std::max(radius, 4.f);
    c.P().FillCircle(x, y, r + 1.5f, theme::Panel);
    c.P().FillCircle(x, y, r, col);
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len > 1e-4f) c.P().Line(x, y, x + dx / len * (r + 7.f), y + dy / len * (r + 7.f), col, 2.f);
}

void DrawMapReadout(ui::Context& c, float x, float y, std::wstring_view text) {
    if (text.empty()) return;
    const float w = c.P().TextWidth(text, 11) + 12;
    const Rect r{x, y, w, 20};
    c.P().FillRoundRect(r, 5, theme::Panel.Alpha(0.92f));
    c.P().StrokeRoundRect(r, 5, theme::Border);
    ui::TextStyle ts;
    ts.size = 11;
    ts.color = theme::Text;
    c.P().Text({r.x + 6, r.y, r.w - 12, r.h}, text, ts);
}

void Tooltip(ui::Context& c, std::wstring_view text) {
    c.NoteTooltip();
    const std::wstring tip(text);
    c.AddOverlay([&c, tip] {
        auto& p = c.P();
        // 長いヒントは折り返し (切らない)、ウィンドウの中に収める (右端・下端で外へはみ出さない)。
        const Rect view = c.Viewport();
        const float wdt = std::min({420.f, p.TextWidth(tip, 12) + 20, std::max(60.f, view.w - 8)});
        const float hgt = std::max(28.f, p.TextHeight(tip, 12, wdt - 20) + 12);
        float x = c.In().mouseX + 14, y = c.In().mouseY + 18;
        if (x + wdt > view.Right() - 4) x = std::max(view.x + 4, view.Right() - 4 - wdt);
        if (y + hgt > view.Bottom() - 4) y = std::max(view.y + 4, c.In().mouseY - 8 - hgt);
        const Rect r{x, y, wdt, hgt};
        DrawSurface(c, r, Surface::Popup, 5.f);
        ui::TextStyle ts;
        ts.size = 12;
        ts.color = theme::Text;
        ts.wrap = true;
        p.Text(r.Inset(10, 0, 10, 0), tip, ts);
    });
}

void CutTextTooltip(ui::Context& c) {
    // (ほかの札が出ている・何かを押さえている (ドラッグ・欄名のつまみ) 間は出さない)
    if (c.CutTextHovered().empty() || c.TooltipShown() || c.Active() != 0 || DraggedThing()) return;
    Tooltip(c, c.CutTextHovered());
}

bool TextField(ui::Context& c, std::string_view idStr, const Rect& r, std::string& value, std::wstring_view placeholder,
               bool enabled, bool selectAllOnFocus) {
    auto& p = c.P();
    const auto& in = c.In();
    const ui::Id id = c.MakeId(idStr);
    const float fs = theme::FontSize;
    const Rect inner = r.Inset(8, 0, 8, 0);
    float& scroll = c.FloatState(id ^ 0x5C5C5C5C5C5C5C5Cull);

    const bool hovered = enabled && c.IsHovered(r);
    if (hovered) c.SetCursor(ui::Cursor::IBeam);
    bool focused = c.Focused() == id;
    if (focused && (!c.InputEnabled() || !enabled)) {
        c.ClearFocus();  // このフィールドの上に開いたオーバーレイ
        focused = false;
    }

    // 1) 入力した文字が先: 同じフレームでフォーカスを外す
    //    クリックがあっても、その直前に入力した (または IME が確定した) 文字を落とさない。
    bool changed = false;
    if (focused) {
        auto& e = c.FocusedEdit();
        bool edited = false;
        for (const auto& k : in.keys) {
            switch (k.key) {
                case ui::Key::Left: e.MoveLeft(k.shift, k.ctrl); break;
                case ui::Key::Right: e.MoveRight(k.shift, k.ctrl); break;
                case ui::Key::Home: e.Home(k.shift); break;
                case ui::Key::End: e.End(k.shift); break;
                case ui::Key::Backspace: edited |= e.Backspace(k.ctrl); break;
                case ui::Key::Delete: edited |= e.Delete(k.ctrl); break;
                case ui::Key::A:
                    if (k.ctrl) e.SelectAll();
                    break;
                case ui::Key::C:
                    if (k.ctrl && e.HasSelection() && c.setClipboardText) c.setClipboardText(e.SelectedText());
                    break;
                case ui::Key::X:
                    if (k.ctrl && e.HasSelection()) {
                        if (c.setClipboardText) c.setClipboardText(e.SelectedText());
                        edited |= e.Insert(L"");
                    }
                    break;
                case ui::Key::V:
                    if (k.ctrl && c.getClipboardText) edited |= e.Insert(c.getClipboardText());
                    break;
                // このフィールドの中で打ったものを戻す (エディターの Ctrl+Z はフォーカス中は来ない)
                case ui::Key::Z:
                    if (k.ctrl) edited |= k.shift ? e.Redo() : e.Undo();
                    break;
                case ui::Key::Y:
                    if (k.ctrl) edited |= e.Redo();
                    break;
                default: break;
            }
            c.ResetCaretBlink();
        }
        if (!in.chars.empty()) edited |= e.Insert(in.chars);
        if (!in.imeResult.empty()) edited |= e.Insert(in.imeResult);
        if (edited) {
            c.ResetCaretBlink();
            std::string nv = WideToUtf8(e.Text());
            if (nv != value) {
                value = std::move(nv);
                changed = true;
            }
        }
    }

    // 2) クリック: フォーカス / キャレットの位置、またはフォーカスを外す。フィールドで押した後に
    //    左ボタンを押している間、選択はマウスに付いていく (押した所から)。
    //    drag: 0 = なし、1 = 選択中、2 = フィールドに入るときに押した (マウスが動かなければ
    //    離したときに全部選ぶ: selectAllOnFocus)。
    float& drag = c.FloatState(id ^ 0xD1A6D1A6D1A6D1A6ull);
    float& pressX = c.FloatState(id ^ 0x9E55E59E55E59E55ull);
    if (hovered && c.MousePressed()) {
        const bool entering = !focused;
        if (!focused) {
            c.FocusText(id, Utf8ToWide(value), false);
            focused = true;
        }
        auto& e = c.FocusedEdit();
        e.SetCaret(p.HitTest(e.Text(), in.mouseX - inner.x + scroll, fs), in.shift);
        if (in.doubleClicked) e.SelectAll();
        drag = entering && selectAllOnFocus && !in.shift && !in.doubleClicked ? 2.f : in.doubleClicked ? 0.f : 1.f;
        pressX = in.mouseX;
        if (drag == 2.f) e.SelectAll();  // すぐ表示する。ドラッグすると、覆った範囲に置き換わる
        c.ResetCaretBlink();
    } else if (focused && !c.FocusIsNew() && (in.pressed[0] || in.pressed[1]) && !r.Contains(in.mouseX, in.mouseY)) {
        c.ClearFocus();
        focused = false;
        drag = 0;
    } else if (focused && drag != 0 && in.down[0]) {
        if (drag == 1.f || std::fabs(in.mouseX - pressX) >= 3.f) {
            auto& e = c.FocusedEdit();
            if (drag == 2.f) e.SetCaret(p.HitTest(e.Text(), pressX - inner.x + scroll, fs), false);  // ドラッグは押した所から始まる
            drag = 1.f;
            e.SetCaret(p.HitTest(e.Text(), in.mouseX - inner.x + scroll, fs), true);
            c.ResetCaretBlink();
        }
    }
    if (drag != 0 && (!in.down[0] || !focused)) drag = 0;

    // 3) 何を描くか。
    std::wstring display;
    size_t caret = 0, selA = 0, selB = 0, compStart = 0, compLen = 0;
    if (focused) {
        c.MarkFocusAlive();
        auto& e = c.FocusedEdit();
        display = e.Text();
        caret = e.Caret();
        selA = e.SelStart();
        selB = e.SelEnd();
        if (!in.imeComposition.empty()) {
            compStart = caret;
            compLen = in.imeComposition.size();
            display.insert(caret, in.imeComposition);
            caret = compStart + std::clamp<size_t>(static_cast<size_t>(std::max(0, in.imeCursor)), 0, compLen);
            selA = selB = 0;
        }
    } else {
        display = Utf8ToWide(value);
    }

    // 枠
    if (focused) p.StrokeRoundRect(r.Inset(-2), theme::Radius + 2, theme::Accent.Alpha(0.25f), 2.f);  // やわらかい輪
    DrawSurface(c, r, Surface::Sunken);
    if (focused || hovered) p.StrokeRoundRect(r, theme::Radius, focused ? theme::Accent : theme::BorderHover);
    if (!enabled) p.FillRoundRect(r, theme::Radius, theme::Bg.Alpha(0.45f));

    // キャレットが見えるようにする。
    const float caretX = p.CaretX(display, caret, fs);
    const float textW = p.TextWidth(display, fs);
    if (focused) {
        if (caretX - scroll > inner.w - 2) scroll = caretX - inner.w + 2;
        if (caretX - scroll < 0) scroll = caretX;
        scroll = std::clamp(scroll, 0.f, std::max(0.f, textW - inner.w + 2));
    } else {
        scroll = 0;
    }

    c.PushClip(inner);
    if (display.empty()) {
        ui::TextStyle ps;
        ps.size = fs;
        ps.color = theme::TextFaint;
        p.Text(inner, placeholder, ps);
    } else {
        if (focused && selA != selB) {
            const float x0 = p.CaretX(display, selA, fs), x1 = p.CaretX(display, selB, fs);
            p.FillRect({inner.x - scroll + x0, r.y + 6, x1 - x0, r.h - 12}, theme::Accent.Alpha(0.45f));
        }
        ui::TextStyle ts;
        ts.size = fs;
        ts.ellipsis = !focused;
        ts.color = enabled ? theme::Text : theme::TextDim;
        const Rect tr = focused ? Rect{inner.x - scroll, r.y, std::max(inner.w + scroll, textW + 4), r.h} : inner;
        p.Text(tr, display, ts);
        if (compLen > 0) {
            const float x0 = p.CaretX(display, compStart, fs), x1 = p.CaretX(display, compStart + compLen, fs);
            p.FillRect({inner.x - scroll + x0, r.Bottom() - 8, x1 - x0, 1.5f}, theme::Text);
        }
    }
    if (focused) {
        const Rect cr{inner.x - scroll + caretX, r.y + 7, 1.5f, r.h - 14};
        if (c.CaretVisible()) p.FillRect(cr, theme::Text);
        c.SetTextInput(cr);
    }
    c.PopClip();
    return changed;
}

bool NumberField(ui::Context& c, std::string_view id, const Rect& r, float& value, float min, float max, std::string& text) {
    if (c.Focused() != c.MakeId(id)) text = std::format("{:g}", value);
    if (!TextField(c, id, r, text, {}, true, true)) return false;
    float v = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (ec != std::errc{} || end != text.data() + text.size() || !std::isfinite(v)) return false;
    const float clamped = std::clamp(v, min, max);
    if (clamped == value) return false;
    value = clamped;
    return true;
}

bool TilePalette(ui::Context& c, std::string_view idStr, const Rect& r, ID2D1Bitmap* bitmap, bool crisp, const TileGridCut& cut,
                 TileSelection& selection, bool pick, std::span<const TileMark> marks) {
    auto& p = c.P();
    p.FillRect(r, theme::ThumbnailBack());
    if (bitmap) {
        if (crisp) {
            p.ImageCrisp(bitmap, r);
        } else {
            p.Image(bitmap, r);
        }
    }
    const float z = std::max(cut.zoom, 0.01f);
    auto cellRect = [&](int col, int row, int w, int h) {
        const float x = r.x + (cut.margin + static_cast<float>(col) * (cut.cellW + cut.spacing)) * z;
        const float y = r.y + (cut.margin + static_cast<float>(row) * (cut.cellH + cut.spacing)) * z;
        const float wd = (static_cast<float>(w) * cut.cellW + static_cast<float>(std::max(w - 1, 0)) * cut.spacing) * z;
        const float ht = (static_cast<float>(h) * cut.cellH + static_cast<float>(std::max(h - 1, 0)) * cut.spacing) * z;
        return Rect{x, y, wd, ht};
    };
    // セルの線 (切り方が見える)。小さすぎると描かない。
    if (cut.columns > 0 && cut.rows > 0 && cut.cellW * z >= 4 && cut.cellH * z >= 4 && cut.columns * cut.rows <= 65536) {
        const Color line = theme::Text.Alpha(theme::IsLight ? 0.22f : 0.16f);
        for (int row = 0; row < cut.rows; ++row) {
            for (int col = 0; col < cut.columns; ++col) p.StrokeRect(cellRect(col, row, 1, 1), line, 1.f);
        }
    }
    // セルの上の形 (当たり): 薄く塗って縁を引く。
    for (const TileMark& m : marks) {
        if (m.points.size() < 3) continue;
        const Rect cell = cellRect(m.column, m.row, 1, 1);
        ui::Path path;
        for (size_t i = 0; i < m.points.size(); ++i) {
            const Vec2 q{cell.x + m.points[i].x * cell.w, cell.y + (1 - m.points[i].y) * cell.h};
            if (i == 0) {
                path.Begin(q);
            } else {
                path.Line(q);
            }
        }
        if (m.color.a > 0) {  // (印: その色で塗るだけ)
            p.FillPath(path, m.color.Alpha(0.6f * m.color.a));
            continue;
        }
        p.FillPath(path, theme::SceneCollider().Alpha(0.40f));
        for (size_t i = 0; i < m.points.size(); ++i) {
            const Vec2 a = m.points[i], b = m.points[(i + 1) % m.points.size()];
            p.Line(cell.x + a.x * cell.w, cell.y + (1 - a.y) * cell.h, cell.x + b.x * cell.w, cell.y + (1 - b.y) * cell.h, theme::SceneCollider(), 1.f);
        }
    }
    // マウスの下のセル。
    auto cellAt = [&](float mx, float my, int& col, int& row) {
        const float sx = (cut.cellW + cut.spacing) * z, sy = (cut.cellH + cut.spacing) * z;
        if (sx <= 0 || sy <= 0) return false;
        col = std::clamp(static_cast<int>(std::floor((mx - r.x - cut.margin * z) / sx)), 0, std::max(cut.columns - 1, 0));
        row = std::clamp(static_cast<int>(std::floor((my - r.y - cut.margin * z) / sy)), 0, std::max(cut.rows - 1, 0));
        return cut.columns > 0 && cut.rows > 0;
    };
    static std::unordered_map<ui::Id, std::pair<int, int>> anchors;  // ドラッグを始めたセル (パレットごと)
    const ui::Id id = c.MakeId(idStr);
    bool done = false;
    TileSelection shown = selection;
    if (pick) {
        const auto b = c.ButtonBehavior(id, r);
        if (b.hovered || b.held) c.SetCursor(ui::Cursor::Hand);
        int col = 0, row = 0;
        const bool on = cellAt(c.In().mouseX, c.In().mouseY, col, row);
        if (on && c.MousePressed() && b.hovered) anchors[id] = {col, row};
        if (const auto it = anchors.find(id); it != anchors.end() && on) {
            shown = {std::min(col, it->second.first), std::min(row, it->second.second), std::abs(col - it->second.first) + 1,
                     std::abs(row - it->second.second) + 1};
            if (!b.held) {  // 離した: 決まり
                selection = shown;
                anchors.erase(it);
                done = true;
            } else {
                c.RequestRedraw();
            }
        } else if (!b.held) {
            anchors.erase(id);
        }
        if (b.hovered && !b.held && on) p.StrokeRect(cellRect(col, row, 1, 1), theme::Accent.Alpha(0.6f), 1.f);
    }
    if (shown.width > 0 && shown.height > 0) {
        const Rect sel = cellRect(shown.column, shown.row, shown.width, shown.height);
        p.FillRect(sel, theme::Accent.Alpha(0.18f));
        p.StrokeRect(sel, theme::Accent, 2.f);
    }
    return done;
}

namespace {
constexpr float kFrameGap = 4.f, kFrameLabel = 14.f;
int FrameColumns(float width) { return std::max(1, static_cast<int>((width + kFrameGap) / (kFrameStripCell + kFrameGap))); }
}  // namespace

float FrameStripHeight(float width, size_t count) {
    const int rows = std::max(1, (static_cast<int>(count) + FrameColumns(width) - 1) / FrameColumns(width));
    return static_cast<float>(rows) * (kFrameStripCell + kFrameLabel + kFrameGap);
}

FrameStripResult FrameStrip(ui::Context& c, std::string_view idStr, const Rect& r, ID2D1Bitmap* bitmap, bool crisp, std::span<const Rect> cells,
                            std::span<const int> labels, int current) {
    static std::unordered_map<ui::Id, int> dragged;  // つかんでいる番号 (帯ごと)
    FrameStripResult out;
    auto& p = c.P();
    c.PushId(idStr);
    const ui::Id strip = c.MakeId("strip");
    const int columns = FrameColumns(r.w);
    auto cellAt = [&](size_t i) {
        const float x = r.x + static_cast<float>(static_cast<int>(i) % columns) * (kFrameStripCell + kFrameGap);
        const float y = r.y + static_cast<float>(static_cast<int>(i) / columns) * (kFrameStripCell + kFrameLabel + kFrameGap);
        return Rect{x, y, kFrameStripCell, kFrameStripCell};
    };
    ui::TextStyle cellText;
    cellText.size = 11;
    cellText.color = theme::TextDim;
    cellText.h = ui::HAlign::Center;
    int under = -1;
    for (size_t i = 0; i < cells.size(); ++i) {
        const Rect box = cellAt(i);
        if (c.IsHovered(box)) under = static_cast<int>(i);
        c.PushId(static_cast<uint64_t>(i + 1));
        const Rect cross{box.Right() - 14, box.y, 14, 14};
        const bool overCross = c.IsHovered(cross);
        const auto b = c.ButtonBehavior(c.MakeId("cell"), box);
        p.FillRect(box, theme::ThumbnailBack());
        if (bitmap && cells[i].w > 0 && cells[i].h > 0) {
            // セルの縦横比を保って入れる。
            const float k = std::min(box.w / cells[i].w, box.h / cells[i].h);
            const Rect dst{box.x + (box.w - cells[i].w * k) * 0.5f, box.y + (box.h - cells[i].h * k) * 0.5f, cells[i].w * k, cells[i].h * k};
            p.ImagePart(bitmap, dst, cells[i], crisp);
        }
        const bool isCurrent = static_cast<int>(i) == current;
        p.StrokeRect(box, isCurrent ? theme::Accent : b.hovered ? theme::TextDim : theme::Border, isCurrent ? 2.f : 1.f);
        p.Text({box.x, box.Bottom(), box.w, kFrameLabel}, i < labels.size() ? std::to_wstring(labels[i]) : std::wstring(), cellText);
        if (b.hovered && !dragged.contains(strip)) {
            p.FillRect(cross, theme::Panel.Alpha(0.9f));
            DrawIcon(c, cross, Icon::Close, overCross ? theme::Text : theme::TextDim, 10);
        }
        if (b.hovered && c.MousePressed() && !overCross) dragged[strip] = static_cast<int>(i);
        if ((b.clicked && overCross) || b.rightClicked) out.removed = static_cast<int>(i);
        c.PopId();
    }
    if (const auto it = dragged.find(strip); it != dragged.end()) {
        if (!c.In().down[0]) {
            const int from = it->second;
            dragged.erase(it);
            if (under >= 0 && under != from && from >= 0 && static_cast<size_t>(from) < cells.size()) {
                out.moveFrom = from;
                out.moveTo = under;
            } else if (under == from) {
                out.clicked = from;
            }
            c.RequestRedraw();
        } else if (under >= 0 && under != it->second) {
            p.StrokeRect(cellAt(static_cast<size_t>(under)), theme::Accent, 2.f);
            c.RequestRedraw();
        }
    }
    c.PopId();
    return out;
}

bool PartButton(ui::Context& c, std::string_view idStr, const Rect& r, ID2D1Bitmap* bitmap, bool crisp, const Rect& source,
                std::wstring_view name, bool selected, bool* hovered) {
    auto& p = c.P();
    const auto b = c.ButtonBehavior(c.MakeId(idStr), r);
    if (hovered) *hovered = b.hovered;
    if (b.hovered) c.SetCursor(ui::Cursor::Hand);
    const float side = std::max(0.f, std::min(r.w - 4, r.h - 18));
    const Rect box{r.x + (r.w - side) * 0.5f, r.y, side, side};
    p.FillRect(box, theme::ThumbnailBack());
    if (bitmap && source.w > 0 && source.h > 0) {
        const float k = std::min(box.w / source.w, box.h / source.h);
        p.ImagePart(bitmap, {box.x + (box.w - source.w * k) * 0.5f, box.y + (box.h - source.h * k) * 0.5f, source.w * k, source.h * k}, source, crisp);
    }
    p.StrokeRect(box, selected ? theme::Accent : b.hovered ? theme::TextDim : theme::Border, selected ? 2.f : 1.f);
    ui::TextStyle ts;
    ts.size = 11;
    ts.color = selected ? theme::Text : theme::TextDim;
    ts.h = ui::HAlign::Center;
    const Rect label{r.x, box.Bottom() + 2, r.w, 15};
    p.PushClip(label);
    p.Text(label, name, ts);
    p.PopClip();
    return b.clicked;
}

bool TileBits(ui::Context& c, std::string_view idStr, const Rect& r, ID2D1Bitmap* bitmap, bool crisp, const TileGridCut& cut,
              std::span<const TileMark> marks, int parts, std::vector<TileBitHit>& hits) {
    TileSelection none;
    TilePalette(c, std::string(idStr) + "_grid", r, bitmap, crisp, cut, none, false, marks);
    auto& p = c.P();
    const float z = std::max(cut.zoom, 0.01f);
    const int n = std::max(parts, 1);
    // マウスの下の小さなます (セルの外は無し)。
    auto at = [&](float mx, float my, TileBitHit& out) {
        const float sx = (cut.cellW + cut.spacing) * z, sy = (cut.cellH + cut.spacing) * z;
        const float lx = mx - r.x - cut.margin * z, ly = my - r.y - cut.margin * z;
        if (sx <= 0 || sy <= 0 || lx < 0 || ly < 0 || cut.cellW <= 0 || cut.cellH <= 0) return false;  // (0 で割らない)
        const int col = static_cast<int>(lx / sx), row = static_cast<int>(ly / sy);
        const float fx = (lx - static_cast<float>(col) * sx) / (cut.cellW * z), fy = (ly - static_cast<float>(row) * sy) / (cut.cellH * z);
        if (col >= cut.columns || row >= cut.rows || fx >= 1 || fy >= 1) return false;
        out = {col, row, std::min(static_cast<int>(fx * static_cast<float>(n)), n - 1), std::min(static_cast<int>(fy * static_cast<float>(n)), n - 1)};
        return true;
    };
    auto rectOf = [&](const TileBitHit& h) {
        const float x = r.x + (cut.margin + static_cast<float>(h.column) * (cut.cellW + cut.spacing)) * z;
        const float y = r.y + (cut.margin + static_cast<float>(h.row) * (cut.cellH + cut.spacing)) * z;
        const float w = cut.cellW * z / static_cast<float>(n), ht = cut.cellH * z / static_cast<float>(n);
        return Rect{x + static_cast<float>(h.sx) * w, y + static_cast<float>(h.sy) * ht, w, ht};
    };
    static std::unordered_map<ui::Id, std::vector<TileBitHit>> strokes;  // ドラッグ中に通ったます
    const ui::Id id = c.MakeId(idStr);
    const auto b = c.ButtonBehavior(id, r);
    if (b.hovered || b.held) c.SetCursor(ui::Cursor::Hand);
    TileBitHit under;
    const bool over = at(c.In().mouseX, c.In().mouseY, under);
    if (b.hovered && c.MousePressed()) strokes[id] = {};
    bool done = false;
    if (const auto it = strokes.find(id); it != strokes.end()) {
        if (over && (b.held || c.MousePressed()) && std::find(it->second.begin(), it->second.end(), under) == it->second.end()) it->second.push_back(under);
        for (const TileBitHit& h : it->second) p.StrokeRect(rectOf(h), theme::Accent, 1.f);
        if (!b.held && !c.MousePressed()) {
            hits = std::move(it->second);
            strokes.erase(it);
            done = !hits.empty();
        } else {
            c.RequestRedraw();
        }
    }
    if (b.hovered && over) p.StrokeRect(rectOf(under), theme::Accent, 2.f);
    return done;
}

bool ShapePoints(ui::Context& c, std::string_view idStr, const Rect& r, ID2D1Bitmap* bitmap, const Rect& source, bool crisp,
                 std::span<const Vec2> outline, std::vector<Vec2>& points, std::span<const Vec2> other) {
    auto& p = c.P();
    p.FillRect(r, theme::ThumbnailBack());
    if (bitmap) p.ImagePart(bitmap, r, source, crisp);
    p.StrokeRect(r, theme::Border, 1.f);
    auto toScreen = [&](Vec2 q) { return Vec2{r.x + q.x * r.w, r.y + (1 - q.y) * r.h}; };
    auto toCell = [&](float x, float y) { return Vec2{std::clamp((x - r.x) / std::max(r.w, 1.f), 0.f, 1.f), std::clamp(1 - (y - r.y) / std::max(r.h, 1.f), 0.f, 1.f)}; };
    // 包む形 1 つ (`strength`: 濃さ。もう 1 つの形は薄く)。
    auto drawShape = [&](std::span<const Vec2> shape, float strength) {
        if (shape.size() < 3) return;
        ui::Path path;
        for (size_t i = 0; i < shape.size(); ++i) {
            if (i == 0) {
                path.Begin(toScreen(shape[i]));
            } else {
                path.Line(toScreen(shape[i]));
            }
        }
        p.FillPath(path, theme::SceneCollider().Alpha(0.35f * strength));
        for (size_t i = 0; i < shape.size(); ++i) {
            const Vec2 a = toScreen(shape[i]), b = toScreen(shape[(i + 1) % shape.size()]);
            p.Line(a.x, a.y, b.x, b.y, theme::SceneCollider().Alpha(strength), 1.5f);
        }
    };
    drawShape(other, 0.4f);
    drawShape(outline, 1.f);
    static std::unordered_map<ui::Id, int> grabbed;  // つかんでいる点 (ウィジェットごと)
    const ui::Id id = c.MakeId(idStr);
    const auto b = c.ButtonBehavior(id, r);
    const float mx = c.In().mouseX, my = c.In().mouseY;
    constexpr float kGrab = 7.f;
    int closest = -1;
    float best = kGrab * kGrab;
    for (size_t i = 0; i < points.size(); ++i) {
        const Vec2 s = toScreen(points[i]);
        const float d = (s.x - mx) * (s.x - mx) + (s.y - my) * (s.y - my);
        if (d <= best) best = d, closest = static_cast<int>(i);
    }
    bool done = false;
    if (b.hovered) c.SetCursor(closest >= 0 ? ui::Cursor::Hand : ui::Cursor::Arrow);
    if (b.hovered && c.MousePressed()) {
        if (closest < 0) {
            points.push_back(toCell(mx, my));
            closest = static_cast<int>(points.size()) - 1;
        }
        grabbed[id] = closest;
    }
    if (const auto it = grabbed.find(id); it != grabbed.end()) {
        if (it->second >= 0 && static_cast<size_t>(it->second) < points.size()) points[static_cast<size_t>(it->second)] = toCell(mx, my);
        if (!b.held) {
            grabbed.erase(it);
            done = true;
        } else {
            c.RequestRedraw();
        }
    }
    if (b.hovered && c.MousePressed(ui::Mouse::Right) && closest >= 0) {
        points.erase(points.begin() + closest);
        done = true;
    }
    for (size_t i = 0; i < points.size(); ++i) {
        const Vec2 s = toScreen(points[i]);
        p.FillCircle(s.x, s.y, static_cast<int>(i) == closest ? 5.f : 4.f, static_cast<int>(i) == closest ? theme::Accent : theme::Text);
    }
    return done;
}

void DrawSelectionBand(ui::Context& c, const Rect& r) {
    if (r.w <= 0 || r.h <= 0) return;
    c.P().FillRect(r, theme::Accent.Alpha(0.12f));
    c.P().StrokeRect(r, theme::Accent.Alpha(0.9f), 1.f);
}

bool Checkbox(ui::Context& c, std::string_view idStr, const Rect& r, bool& value, std::wstring_view label, bool mixed) {
    auto& p = c.P();
    const auto b = c.ButtonBehavior(c.MakeId(idStr), r);
    if (b.hovered) c.SetCursor(ui::Cursor::Hand);
    const Rect box{r.x, r.y + (r.h - 16) * 0.5f, 16, 16};
    const bool filled = value || mixed;
    DrawSurface(c, box, filled ? (b.hovered ? Surface::AccentHovered : Surface::Accent) : Surface::Sunken, 3.f);
    if (!filled && b.hovered) p.StrokeRoundRect(box, 3, theme::BorderHover);
    if (filled) DrawIcon(c, box, mixed ? Icon::Dash : Icon::Check, theme::OnAccent());
    ui::TextStyle ts;
    ts.size = theme::FontSize;
    ts.color = theme::Text;
    p.Text({box.Right() + 8, r.y, r.w - 24, r.h}, label, ts);
    if (b.clicked) {
        value = mixed ? true : !value;
        return true;
    }
    return false;
}

namespace {
constexpr float kCheckBoxW = 16.f, kCheckLabelGap = 8.f, kCountGap = 5.f;
}  // namespace

namespace {
constexpr float kCountMarkW = 14.f, kCountMarkGap = 2.f;  // 名前の前の印
}  // namespace

float CheckboxCountWidth(ui::Context& c, std::wstring_view label, std::wstring_view count, std::optional<Icon> mark) {
    float w = kCheckBoxW;
    if (count.empty()) return w + (label.empty() ? 0.f : kCheckLabelGap + c.P().TextWidth(label, theme::FontSize)) + 2.f;
    w += kCheckLabelGap;
    if (mark) w += kCountMarkW + kCountMarkGap;
    if (!label.empty()) w += c.P().TextWidth(label, theme::FontSize) + kCountGap;
    return w + c.P().TextWidth(count, theme::FontSize, true) + 2.f;
}

bool CheckboxCount(ui::Context& c, std::string_view id, const Rect& r, bool& value, std::wstring_view label,
                   std::wstring_view count, ui::Color countColor, std::optional<Icon> mark, float markAlpha) {
    if (count.empty()) return Checkbox(c, id, r, value, label);
    // 並び: [箱] 印 名前 数  (箱と押せる所は Checkbox の 1 本の道で。名前は印の後ろに自分で書く)
    const bool changed = Checkbox(c, id, r, value, {});
    float x = r.x + kCheckBoxW + kCheckLabelGap;
    if (mark) {
        DrawIcon(c, {x, r.y, kCountMarkW, r.h}, *mark, countColor.Alpha(markAlpha), 13);
        x += kCountMarkW + kCountMarkGap;
    }
    if (!label.empty()) {
        ui::TextStyle ls;
        ls.size = theme::FontSize;
        ls.color = theme::Text;
        const float lw = c.P().TextWidth(label, theme::FontSize);
        c.P().Text({x, r.y, lw + 1.f, r.h}, label, ls);
        x += lw + kCountGap;
    }
    ui::TextStyle ts;
    ts.size = theme::FontSize;
    ts.bold = true;
    ts.color = countColor;
    c.P().Text({x, r.y, std::max(0.f, r.Right() - x), r.h}, count, ts);
    return changed;
}

namespace {
constexpr float kTrackW = 40.f, kLabelGap = 8.f;
}  // namespace

float SwitchWidth(ui::Context& c, std::wstring_view offLabel, std::wstring_view onLabel) {
    float w = kTrackW;
    if (!offLabel.empty()) w += c.P().TextWidth(offLabel, theme::FontSize) + kLabelGap;
    if (!onLabel.empty()) w += c.P().TextWidth(onLabel, theme::FontSize) + kLabelGap;
    return w;
}

bool Switch(ui::Context& c, std::string_view idStr, float x, float y, bool& on, std::wstring_view offLabel, std::wstring_view onLabel) {
    auto& p = c.P();
    const ui::Id id = c.MakeId(idStr);
    const Rect all{x, y, SwitchWidth(c, offLabel, onLabel), kSwitchH};
    const auto b = c.ButtonBehavior(id, all);
    if (b.hovered) c.SetCursor(ui::Cursor::Hand);
    if (b.clicked) on = !on;

    // つまみの位置: 0 = 左 (オフ) .. 1 = 右 (オン)。数フレームかけてそこへ滑る。
    float& pos = c.FloatState(id ^ 0x5717C85717C85717ull, on ? 1.f : 0.f);
    const float target = on ? 1.f : 0.f;
    if (pos != target) {
        pos = target > pos ? std::min(target, pos + 0.2f) : std::max(target, pos - 0.2f);
        c.RequestAnimation();
    }

    ui::TextStyle ts;
    ts.size = theme::FontSize;
    float cx = x;
    if (!offLabel.empty()) {
        const float tw = p.TextWidth(offLabel, ts.size);
        ts.color = !on ? theme::Text : theme::TextFaint;
        ts.bold = !on;
        p.Text({cx, y, tw + 2, kSwitchH}, offLabel, ts);
        cx += tw + kLabelGap;
    }
    const Rect track{cx, y, kTrackW, kSwitchH};
    const float r = kSwitchH * 0.5f;
    // つまみが右へ行くにつれて、溝が灰色からアクセントの色に変わる。
    p.FillRoundRect(track, r, Mix(theme::SwitchOff(), b.hovered ? theme::AccentHover : theme::Accent, pos));
    if (pos < 1.f) p.StrokeRoundRect(track, r, theme::Border.Alpha(1.f - pos));
    const float knobR = r - 2.f;
    const float kx = track.x + r + (track.w - 2.f * r) * pos;
    p.FillCircle(kx, track.y + r + 0.8f, knobR, theme::Shadow.Alpha(0.35f));  // その下のやわらかい影
    p.FillCircle(kx, track.y + r, knobR, theme::SwitchKnob());
    cx += kTrackW + kLabelGap;
    if (!onLabel.empty()) {
        const float tw = p.TextWidth(onLabel, ts.size);
        ts.color = on ? theme::Text : theme::TextFaint;
        ts.bold = on;
        p.Text({cx, y, tw + 2, kSwitchH}, onLabel, ts);
    }
    return b.clicked;
}

void DrawThumbnail(ui::Context& c, const Rect& r, ID2D1Bitmap* bitmap, bool dimmed) {
    auto& p = c.P();
    p.FillRoundRect(r, 3, theme::ThumbnailBack());
    if (!bitmap) return;
    const D2D1_SIZE_F size = bitmap->GetSize();
    if (size.width <= 0 || size.height <= 0) return;
    const float k = std::min(r.w / size.width, r.h / size.height);
    const float w = size.width * k, h = size.height * k;
    p.Image(bitmap, {r.x + (r.w - w) * 0.5f, r.y + (r.h - h) * 0.5f, w, h}, dimmed ? 0.45f : 1.f);
}

float FontSample(ui::Context& c, const Rect& r, IDWriteFactory* dwrite, IDWriteFontCollection* collection, const std::wstring& family,
                 std::wstring_view text, float size) {
    Microsoft::WRL::ComPtr<IDWriteTextFormat> format;
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush;
    ID2D1DeviceContext* dc = c.P().DC();
    const ui::Color col = theme::Text;
    if (!dwrite || r.w <= 0 ||
        FAILED(dwrite->CreateTextFormat(family.c_str(), collection, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"ja-jp", &format)) ||
        FAILED(dwrite->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), format.Get(), r.w, 1e5f, &layout)) ||
        FAILED(dc->CreateSolidColorBrush(D2D1::ColorF(col.r, col.g, col.b, col.a), &brush))) {
        return 0;
    }
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    dc->DrawTextLayout({r.x, r.y}, layout.Get(), brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    return m.height;
}

bool Slider(ui::Context& c, std::string_view idStr, const Rect& r, float& value, float min, float max) {
    auto& p = c.P();
    const ui::Id id = c.MakeId(idStr);
    const auto b = c.ButtonBehavior(id, r);
    if (b.hovered || b.held) c.SetCursor(ui::Cursor::Hand);
    KeepOrnamentOff(c, r);  // (箱が無いので、いつも: 白いつまみが冬の雪だるまなどの白い絵に紛れないように)
    constexpr float knobR = 6.f;
    const float x0 = r.x + knobR, x1 = r.Right() - knobR;
    bool changed = false;
    if (b.held && x1 > x0 && max > min) {
        const float t = std::clamp((c.In().mouseX - x0) / (x1 - x0), 0.f, 1.f);
        const float v = min + t * (max - min);
        if (v != value) {
            value = v;
            changed = true;
        }
    }
    const float t = max > min ? std::clamp((value - min) / (max - min), 0.f, 1.f) : 0.f;
    const float cy = r.y + r.h * 0.5f;
    const float kx = x0 + (x1 - x0) * t;
    p.FillRoundRect({x0, cy - 2, x1 - x0, 4}, 2, theme::SwitchOff());
    p.FillRoundRect({x0, cy - 2, kx - x0, 4}, 2, b.hovered || b.held ? theme::AccentHover : theme::Accent);
    p.FillCircle(kx, cy + 0.8f, knobR, theme::Shadow.Alpha(0.35f));  // その下のやわらかい影
    p.FillCircle(kx, cy, knobR, theme::SwitchKnob());
    p.FillCircle(kx, cy, knobR - 3.5f, b.held ? theme::Accent : theme::SwitchOff());
    return changed;
}

FaderResult VFader(ui::Context& c, std::string_view idStr, const Rect& r, float& position, std::span<const float> ticks, float detent,
                   bool enabled) {
    auto& p = c.P();
    FaderResult res;
    const ui::Id id = c.MakeId(idStr);
    float& raw = c.FloatState(id ^ 0xFADE0FADE0FADE01ull);  // ドラッグ中の、止まる前の位置
    ui::Context::ButtonResult b;
    if (enabled) b = c.ButtonBehavior(id, r);
    if (b.hovered || b.held) c.SetCursor(ui::Cursor::SizeNS);
    KeepOrnamentOff(c, r);
    constexpr float knobH = 12.f;
    const float y0 = r.y + knobH * 0.5f, y1 = r.Bottom() - knobH * 0.5f;  // 1 と 0 の所
    const float travel = std::max(1.f, y1 - y0);
    const bool fresh = b.held && b.hovered && c.In().pressed[0];
    if (fresh) {
        raw = std::clamp(position, 0.f, 1.f);
        res.pressed = true;
    }
    if (b.doubleClicked) {
        res.reset = true;
        if (detent >= 0) raw = detent;  // (続けてドラッグすると、戻した所から)
    }
    res.rightClicked = b.rightClicked;
    res.held = b.held;
    if (b.held && !fresh && c.In().mouseDY != 0.f) {
        const bool fine = c.In().shift;
        raw = std::clamp(raw - c.In().mouseDY / travel * (fine ? 0.1f : 1.f), 0.f, 1.f);
        float v = raw;
        if (!fine && detent >= 0 && std::fabs(raw - detent) < 0.015f) v = detent;
        if (v != position) {
            position = v;
            res.changed = true;
        }
    }
    const float t = std::clamp(position, 0.f, 1.f);
    const float cx = std::round(r.x + r.w * 0.5f);
    const float ky = y1 - travel * t;
    // 目盛り (溝の両側)。止まる所は長く、濃く。
    for (const float tick : ticks) {
        const float ty = std::round(y1 - travel * std::clamp(tick, 0.f, 1.f)) + 0.5f;
        const bool main = detent >= 0 && std::fabs(tick - detent) < 1e-4f;
        const float len = main ? r.w * 0.5f - 2.f : std::min(8.f, r.w * 0.5f - 4.f);
        const ui::Color col = main ? theme::TextDim : theme::TextFaint;
        p.Line(cx - 4.f - len, ty, cx - 4.f, ty, col);
        p.Line(cx + 4.f, ty, cx + 4.f + len, ty, col);
    }
    const ui::Color on = !enabled ? theme::TextFaint : b.hovered || b.held ? theme::AccentHover : theme::Accent;
    p.FillRoundRect({cx - 2, y0, 4, y1 - y0}, 2, theme::SwitchOff());
    p.FillRoundRect({cx - 2, ky, 4, y1 - ky}, 2, on);
    const float kw = std::min(r.w - 4.f, 30.f);
    const Rect knob{cx - kw * 0.5f, ky - knobH * 0.5f, kw, knobH};
    p.FillRoundRect({knob.x, knob.y + 1.f, knob.w, knob.h}, 3, theme::Shadow.Alpha(0.35f));  // その下のやわらかい影
    p.FillRoundRect(knob, 3, theme::SwitchKnob());
    p.Line(knob.x + 4, ky, knob.Right() - 4, ky, b.held ? theme::Accent : theme::SwitchOff(), 2.f);
    return res;
}

void LevelMeter(ui::Context& c, const Rect& r, float level, float hold, float warn, float clip, bool active) {
    auto& p = c.P();
    KeepOrnamentOff(c, r);
    p.FillRoundRect(r, 2, theme::SwitchOff());
    if (!active || r.h <= 0) return;
    const auto yOf = [&](float t) { return r.Bottom() - r.h * std::clamp(t, 0.f, 1.f); };
    const float top = yOf(level);
    // 下から: ふつう -> 大きい (warn から) -> 割れる手前 (clip から)。
    const struct {
        float from, to;
        ui::Color color;
    } zones[] = {{0.f, warn, theme::MeterLow()}, {warn, clip, theme::MeterMid()}, {clip, 1.f, theme::MeterHigh()}};
    for (const auto& z : zones) {
        const float a = yOf(z.to), bottom = yOf(z.from);
        const float y = std::max(a, top);
        if (y < bottom) p.FillRect({r.x, y, r.w, bottom - y}, z.color);
    }
    if (hold >= 0 && hold > 0.001f) {
        const ui::Color hc = hold >= clip ? theme::MeterHigh() : hold >= warn ? theme::MeterMid() : theme::MeterLow();
        const float hy = std::round(yOf(hold));
        p.FillRect({r.x, hy - 1.f, r.w, 2.f}, hc);
    }
}

void OverrideMark(ui::Context& c, float cx, float cy) {
    c.P().FillCircle(cx, cy, 3.5f, theme::Shadow.Alpha(0.35f));
    c.P().FillCircle(cx, cy, 2.75f, theme::OverrideMark());
}

CurveEditResult CurveEditor(ui::Context& c, std::string_view idStr, const Rect& r, std::span<const Vec2> points, std::span<const Vec2> line,
                            std::span<const Vec2> reference, std::span<const float> guidesX) {
    CurveEditResult out;
    auto& p = c.P();
    DrawSurface(c, r, Surface::Sunken, 4.f);
    const Rect area = r.Inset(8);
    if (area.w < 20 || area.h < 20) return out;
    KeepOrnamentOff(c, r);
    auto toScreen = [&](Vec2 v) { return Vec2{area.x + std::clamp(v.x, 0.f, 1.f) * area.w, area.Bottom() - std::clamp(v.y, 0.f, 1.f) * area.h}; };
    auto toValue = [&](float sx, float sy) {
        return Vec2{std::clamp((sx - area.x) / area.w, 0.f, 1.f), std::clamp((area.Bottom() - sy) / area.h, 0.f, 1.f)};
    };
    // 目盛り (4 分の 1 ごと) と目安の縦線。
    for (int k = 1; k < 4; ++k) {
        const float t = static_cast<float>(k) / 4.f;
        p.Line(area.x, area.Bottom() - t * area.h, area.Right(), area.Bottom() - t * area.h, theme::TextFaint.Alpha(0.25f));
        p.Line(area.x + t * area.w, area.y, area.x + t * area.w, area.Bottom(), theme::TextFaint.Alpha(0.25f));
    }
    for (const float g : guidesX) {
        if (g > 0 && g < 1) p.Line(area.x + g * area.w, area.y, area.x + g * area.w, area.Bottom(), theme::TextDim.Alpha(0.6f));
    }
    std::vector<Vec2> screen;
    auto polyline = [&](std::span<const Vec2> v, ui::Color color, float width) {
        if (v.size() < 2) return;
        screen.clear();
        for (const Vec2 q : v) screen.push_back(toScreen(q));
        p.Polyline(screen, color, width);
    };
    polyline(reference, theme::TextFaint, 1.f);
    polyline(line, theme::Accent, 2.f);
    // 点 (当たりは丸より少し広く)。
    const std::string key(idStr);
    const auto bg = c.ButtonBehavior(c.MakeId(key + "#area"), area);
    bool onPoint = false;
    for (size_t i = 0; i < points.size(); ++i) {
        const Vec2 s = toScreen(points[i]);
        const Rect hit{s.x - 7, s.y - 7, 14, 14};
        const ui::Id pid = c.MakeId(key + "#p" + std::to_string(i));
        const bool wasActive = c.Active() == pid;
        const auto b = c.ButtonBehavior(pid, hit);
        onPoint = onPoint || b.hovered || b.held;
        if (b.hovered || b.held) c.SetCursor(ui::Cursor::Hand);
        if (b.held) {
            if (c.In().pressed[0]) out.pressed = true;
            out.dragged = static_cast<int>(i);
            out.to = toValue(c.In().mouseX, c.In().mouseY);
        }
        if (b.clicked || (wasActive && c.In().released[0])) out.released = true;
        if (b.rightClicked) out.removed = static_cast<int>(i);
        const bool hot = b.hovered || b.held;
        p.FillCircle(s.x, s.y, hot ? 5.5f : 4.5f, theme::Shadow.Alpha(0.35f));
        p.FillCircle(s.x, s.y, hot ? 4.5f : 3.5f, hot ? theme::Text : theme::Accent);
    }
    // 何も無い所のダブルクリック: 点を足す (図の当たりは点より先に取る: 後に取った物が押したものになるので)。
    if (bg.doubleClicked && !onPoint) {
        out.added = true;
        out.at = toValue(c.In().mouseX, c.In().mouseY);
    }
    return out;
}

DirectionPadResult DirectionPad(ui::Context& c, std::string_view idStr, const Rect& r, Vec2& point, std::span<const float> rings, bool enabled) {
    DirectionPadResult out;
    auto& p = c.P();
    constexpr float kDot = 6.f;  // 点の半径 (縁の点がはみ出さないように円をその分小さく)
    const float radius = std::floor(std::min(r.w, r.h) * 0.5f) - kDot - 1.f;
    if (radius < 16.f) return out;
    KeepOrnamentOff(c, r);
    const float cx = std::round(r.x + r.w * 0.5f), cy = std::round(r.y + r.h * 0.5f);
    const Rect disc{cx - radius, cy - radius, 2 * radius, 2 * radius};
    const ui::Id id = c.MakeId(idStr);
    ui::Context::ButtonResult b;
    if (enabled) b = c.ButtonBehavior(id, {disc.x - kDot, disc.y - kDot, disc.w + 2 * kDot, disc.h + 2 * kDot});
    if (b.hovered || b.held) c.SetCursor(ui::Cursor::Hand);
    out.held = b.held;
    out.pressed = b.held && c.In().pressed[0];
    out.reset = b.doubleClicked;
    if (b.held && !b.doubleClicked) {
        float x = (c.In().mouseX - cx) / radius, y = (cy - c.In().mouseY) / radius;
        const float len = std::sqrt(x * x + y * y);
        if (len > 1.f) x /= len, y /= len;
        if (x != point.x || y != point.y) {
            point = {x, y};
            out.changed = true;
        }
    }
    // 円 (縁の暗い線の上に、くぼんだ面の色)。
    p.FillCircle(cx, cy, radius + 1.f, theme::EdgeOuter());
    p.FillCircle(cx, cy, radius, theme::Field);
    // 距離の輪と、前後左右の線。
    std::vector<Vec2> ring;
    for (const float t : rings) {
        if (!(t > 0.f && t < 1.f)) continue;
        ring.clear();
        for (int k = 0; k <= 64; ++k) {
            const float a = static_cast<float>(k) / 64.f * 6.2831853f;
            ring.push_back({cx + std::cos(a) * radius * t, cy + std::sin(a) * radius * t});
        }
        p.Polyline(ring, theme::TextFaint.Alpha(0.35f));
    }
    p.Line(cx, disc.y + 4, cx, disc.Bottom() - 4, theme::TextFaint.Alpha(0.35f));
    p.Line(disc.x + 4, cy, disc.Right() - 4, cy, theme::TextFaint.Alpha(0.35f));
    // 頭の印: 丸い頭・上 (前) に鼻・両側に耳。
    const float head = std::clamp(radius * 0.11f, 7.f, 12.f);
    const ui::Color headColor = theme::TextDim;
    p.FillCircle(cx - head, cy, head * 0.32f, headColor);  // 耳
    p.FillCircle(cx + head, cy, head * 0.32f, headColor);
    ui::Path nose;
    nose.Begin({cx - head * 0.45f, cy - head * 0.75f});
    nose.Line({cx, cy - head * 1.45f});
    nose.Line({cx + head * 0.45f, cy - head * 0.75f});
    p.FillPath(nose, headColor);
    p.FillCircle(cx, cy, head, headColor);
    // 頭から点への線と、点。
    const float px = cx + std::clamp(point.x, -1.f, 1.f) * radius, py = cy - std::clamp(point.y, -1.f, 1.f) * radius;
    const bool hot = b.hovered || b.held;
    const ui::Color dot = !enabled ? theme::TextFaint : hot ? theme::AccentHover : theme::Accent;
    p.Line(cx, cy, px, py, dot.Alpha(0.6f), 1.5f);
    p.FillCircle(px, py + 0.8f, kDot, theme::Shadow.Alpha(0.35f));
    p.FillCircle(px, py, kDot, theme::SwitchKnob());
    p.FillCircle(px, py, kDot - 2.5f, dot);
    return out;
}

namespace {

constexpr float kStripLabelH = 18.f;  // 時間の帯の上の段 (印の名前)
constexpr float kStripTrackH = 22.f;  // 溝
constexpr float kStripPad = 8.f;      // 溝の左右の端から 0 秒と終わりまで

Rect StripTrack(const Rect& r) { return {r.x, r.y + kStripLabelH, r.w, kStripTrackH}; }

// 目盛りの間 (秒): 隣と `minGap` DIP より近づかない、一番細かいきりのよい数。
float TickStep(float duration, float width, float minGap) {
    static constexpr float kSteps[] = {0.05f, 0.1f, 0.2f, 0.25f, 0.5f, 1.f, 2.f, 5.f, 10.f, 15.f, 30.f, 60.f, 120.f, 300.f, 600.f, 1800.f, 3600.f};
    if (duration <= 0 || width <= 0) return 1.f;
    const float perSecond = width / duration;
    for (const float s : kSteps) {
        if (s * perSecond >= minGap) return s;
    }
    return kSteps[std::size(kSteps) - 1];
}

}  // namespace

float TimeStripX(const Rect& r, float duration, float t) {
    const float x0 = r.x + kStripPad, x1 = r.Right() - kStripPad;
    if (duration <= 0 || x1 <= x0) return x0;
    return x0 + (x1 - x0) * std::clamp(t / duration, 0.f, 1.f);
}

float TimeStripTime(const Rect& r, float duration, float x) {
    const float x0 = r.x + kStripPad, x1 = r.Right() - kStripPad;
    if (duration <= 0 || x1 <= x0) return 0.f;
    return duration * std::clamp((x - x0) / (x1 - x0), 0.f, 1.f);
}

void DrawTimeStrip(ui::Context& c, const Rect& r, float duration, float cursor) {
    auto& p = c.P();
    const Rect track = StripTrack(r);
    DrawSurface(c, track, Surface::Sunken, 3.f);
    const float step = TickStep(duration, r.w - 2 * kStripPad, 44.f);
    ui::TextStyle ts;
    ts.size = 10;
    ts.color = theme::TextFaint;
    ts.h = ui::HAlign::Center;
    const int count = duration > 0 ? static_cast<int>(std::floor(duration / step + 1e-4f)) : 0;
    for (int i = 0; i <= count; ++i) {
        const float t = static_cast<float>(i) * step;
        const float x = TimeStripX(r, duration, t);
        p.Line(x, track.Bottom() - 6, x, track.Bottom() - 1, theme::TextFaint, 1.f);
        const std::wstring label = std::format(L"{:g}s", std::round(t * 100.f) / 100.f);  // (0.30000001 でなく 0.3)
        const float lw = 40.f;
        const float lx = std::clamp(x - lw * 0.5f, r.x, r.Right() - lw);
        p.Text({lx, track.Bottom() + 2, lw, r.Bottom() - track.Bottom() - 2}, label, ts);
    }
    if (cursor >= 0) {
        const float x = TimeStripX(r, duration, cursor);
        p.Line(x, track.y + 2, x, track.Bottom() - 2, theme::Accent, 2.f);
    }
}

Rect TimeMarkerRect(const Rect& strip, float x) {
    const Rect track = StripTrack(strip);
    return {x - 7, strip.y, 14, track.Bottom() - strip.y};
}

void DrawTimeMarker(ui::Context& c, const Rect& strip, float x, std::wstring_view label, bool selected, bool hovered) {
    auto& p = c.P();
    const Rect track = StripTrack(strip);
    const Color color = selected ? theme::Accent : hovered ? theme::Text : theme::TextDim;
    // ▲ (底は溝の下の近く) と、その先から溝の上までの線。
    const float base = track.Bottom() - 3, apex = base - 9;
    ui::Path tri;
    tri.Begin({x - 5.5f, base});
    tri.Line({x, apex});
    tri.Line({x + 5.5f, base});
    p.FillPath(tri, color);
    p.Line(x, track.y + 2, x, apex, color, selected ? 2.f : 1.f);
    if (!label.empty()) {
        ui::TextStyle ts;
        ts.size = 11;
        ts.color = color;
        ts.bold = selected;
        ts.h = ui::HAlign::Center;
        const float lw = std::min(120.f, std::max(24.f, p.TextWidth(label, 11, selected) + 8));
        const float lx = std::clamp(x - lw * 0.5f, strip.x, std::max(strip.x, strip.Right() - lw));
        p.Text({lx, strip.y, lw, kStripLabelH - 2}, label, ts);
    }
}

Rect TimelineKeyRect(const Rect& lane, float x) { return {x - 7, lane.y + lane.h * 0.5f - 7, 14, 14}; }

void DrawTimelineKey(ui::Context& c, const Rect& lane, float x, bool hold, bool selected, bool hovered) {
    auto& p = c.P();
    const float cy = lane.y + lane.h * 0.5f, s = selected || hovered ? 6.5f : 5.5f;
    const Color color = selected ? theme::Accent : hovered ? theme::Text : theme::TextDim;
    if (hold) {
        p.FillRect({x - s * 0.8f, cy - s * 0.8f, s * 1.6f, s * 1.6f}, color);
        return;
    }
    ui::Path d;
    d.Begin({x, cy - s});
    d.Line({x + s, cy});
    d.Line({x, cy + s});
    d.Line({x - s, cy});
    p.FillPath(d, color);
}

void DrawTimelineSpan(ui::Context& c, const Rect& bar, std::wstring_view label, bool selected, bool hovered) {
    auto& p = c.P();
    const Rect r = bar.Inset(0, 4, 0, 4);
    if (r.w <= 0) return;
    const Color fill = theme::Accent.Alpha(selected ? 0.85f : hovered ? 0.6f : 0.45f);
    p.FillRoundRect(r, 3.f, fill);
    if (selected) p.StrokeRoundRect(r, 3.f, theme::Text, 1.f);
    if (r.w > 24 && !label.empty()) {
        ui::TextStyle ts;
        ts.size = 11;
        ts.color = theme::InkOn(fill);
        ts.v = ui::VAlign::Center;
        p.PushClip(r);
        p.Text({r.x + 5, r.y, r.w - 8, r.h}, label, ts);
        p.PopClip();
    }
}

Rect TimelineEventRect(const Rect& lane, float x) { return {x - 5, lane.y + 2, 14, lane.h - 4}; }

void DrawTimelineEvent(ui::Context& c, const Rect& lane, float x, std::wstring_view label, bool selected, bool hovered) {
    auto& p = c.P();
    const Color color = selected ? theme::Accent : hovered ? theme::Text : theme::TextDim;
    p.Line(x, lane.y + 3, x, lane.Bottom() - 3, color, selected ? 2.f : 1.5f);
    ui::Path flag;
    flag.Begin({x, lane.y + 4});
    flag.Line({x + 9, lane.y + 8});
    flag.Line({x, lane.y + 12});
    p.FillPath(flag, color);
    if (!label.empty()) {
        ui::TextStyle ts;
        ts.size = 11;
        ts.color = color;
        ts.bold = selected;
        ts.v = ui::VAlign::Center;
        p.Text({x + 12, lane.y, std::min(140.f, std::max(0.f, lane.Right() - x - 12)), lane.h}, label, ts);
    }
}

void DrawTimelineCursor(ui::Context& c, float x, float top, float bottom) { c.P().Line(x, top, x, bottom, theme::Accent, 2.f); }

Rect Panel(ui::Context& c, const Rect& r, std::wstring_view title) {
    auto& p = c.P();
    DrawSurface(c, r, Surface::Panel, 6.f);
    Rect body = r;
    const Rect header = ui::TakeTop(body, 30);
    const theme::Gradient hg = theme::Raised(theme::PanelHeader);
    p.FillRoundRectGradient(header.Inset(1, 1, 1, 0), 5.f, hg.top, hg.bottom);
    ui::TextStyle ts;
    ts.size = 12;
    ts.bold = true;
    ts.color = theme::TextDim;
    p.Text(header.Inset(12, 0, 12, 0), title, ts);
    p.FillRect({r.x, header.Bottom() - 1, r.w, 1}, theme::Border);
    return body;
}

float BeginScroll(ui::Context& c, std::string_view idStr, const Rect& view, float contentHeight) {
    float& off = c.FloatState(c.MakeId(idStr));
    const float maxOff = std::max(0.f, contentHeight - view.h);
    if (c.IsHovered(view) && c.In().wheel != 0.f) off -= c.In().wheel * 60.f;
    off = std::clamp(off, 0.f, maxOff);
    c.PushClip(view);
    return off;
}

void EndScroll(ui::Context& c, std::string_view idStr, const Rect& view, float contentHeight) {
    c.PopClip();
    if (contentHeight <= view.h) return;
    auto& p = c.P();
    const ui::Id id = c.MakeId(idStr);
    float& off = c.FloatState(id);
    const float maxOff = contentHeight - view.h;
    const Rect track{view.Right() - 9, view.y + 3, 6, view.h - 6};
    const float thumbH = std::max(28.f, track.h * view.h / contentHeight);
    const float travel = std::max(1.f, track.h - thumbH);
    const Rect thumb{track.x, track.y + travel * (off / maxOff), track.w, thumbH};

    const ui::Id tid = id ^ 0x7475786275756D74ull;
    float& grab = c.FloatState(tid);
    const auto b = c.ButtonBehavior(tid, thumb.Inset(-3));
    if (b.hovered && c.MousePressed()) grab = c.In().mouseY - thumb.y;
    if (c.Active() == tid && c.In().down[0]) {
        const float nv = std::clamp((c.In().mouseY - grab - track.y) / travel * maxOff, 0.f, maxOff);
        if (nv != off) {
            off = nv;
            c.RequestRedraw();
        }
    }
    const bool hot = b.hovered || c.Active() == tid;
    const theme::Gradient tg = theme::Raised(hot ? theme::ScrollThumbHot : theme::ScrollThumb);
    p.FillRoundRectGradient(thumb, 3, tg.top, tg.bottom);
}

void ScrollToEnd(ui::Context& c, std::string_view idStr) { c.FloatState(c.MakeId(idStr)) = 1e9f; }

bool ScrollAtEnd(ui::Context& c, std::string_view idStr, const Rect& view, float contentHeight) {
    return c.FloatState(c.MakeId(idStr)) >= std::max(0.f, contentHeight - view.h) - 1.f;
}

namespace {
constexpr float kItemH = 28.f;
constexpr float kSepH = 9.f;
constexpr float kPad = 5.f;
}  // namespace

Rect MenuRect(const ui::Context& c, const Popup& popup, const std::vector<MenuItem>& items, float width) {
    float h = kPad * 2;
    for (const auto& it : items) h += it.separator ? kSepH : kItemH;
    const Rect& vp = c.Viewport();
    h = std::min(h, std::max(kPad * 2 + kItemH, vp.h - 8));  // (ウィンドウより高い: スクロールする - MenuPopup)
    const float x = std::clamp(popup.x, vp.x + 4, std::max(vp.x + 4, vp.Right() - width - 4));
    const float y = std::clamp(popup.y, vp.y + 4, std::max(vp.y + 4, vp.Bottom() - h - 4));
    return {x, y, width, h};
}

namespace {

// `box` の中の 1 つのメニューの行 (描く。ウィンドウより高ければスクロールする)。クリックされた行を
// 返す (開いたフレームのものは除く: `fresh`)。なければ -1。`hovered`: マウスの下の行 (-1)。
// `openRow`: マウスの下にあるかのように見せる行 (そのメニューが開いている)。
int MenuBox(ui::Context& c, const Rect& box, const std::vector<MenuItem>& items, bool fresh, int openRow = -1, int* hovered = nullptr) {
    auto& p = c.P();
    DrawSurface(c, box, Surface::Popup, 6.f);
    if (hovered) *hovered = -1;

    int clicked = -1;
    // ウィンドウより高いリスト (MenuRect が箱をその中に収める): 行はスクロールする (ホイール、バー)。
    float content = 0;
    for (const auto& it : items) content += it.separator ? kSepH : kItemH;
    const Rect view{box.x, box.y + kPad, box.w, box.h - kPad * 2};
    const bool scrolls = content > view.h + 0.5f;
    const float off = scrolls ? BeginScroll(c, "menu_scroll", view, content) : 0.f;
    float y = view.y - off;
    const bool checks = std::any_of(items.begin(), items.end(), [](const MenuItem& it) { return it.checked; });
    c.PushId("menu");
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& it = items[i];
        if (it.separator) {
            Separator(c, box.x + 8, y + kSepH * 0.5f, box.w - 16);
            y += kSepH;
            continue;
        }
        const Rect row{box.x + kPad, y, box.w - kPad * 2 - (scrolls ? 10.f : 0.f), kItemH};
        const bool seen = row.Bottom() > view.y && row.y < view.Bottom();  // (スクロールで外に出た: 押されない)
        c.PushId(static_cast<uint64_t>(i));
        const auto b = it.enabled && seen ? c.ButtonBehavior(c.MakeId("item"), row) : ui::Context::ButtonResult{};
        c.PopId();
        if (b.hovered && hovered) *hovered = static_cast<int>(i);
        DrawRow(c, row, {false, b.hovered || static_cast<int>(i) == openRow, true});
        ui::TextStyle ts;
        ts.size = theme::FontSize;
        ts.color = it.enabled ? theme::Text : theme::TextFaint;
        if (it.checked) DrawIcon(c, {row.x + 2, row.y, 24, row.h}, Icon::Check, ts.color);
        p.Text(row.Inset(checks ? 28.f : 10.f, 0, it.submenu ? 28.f : 10.f, 0), it.label, ts);
        if (it.submenu) {
            DrawIcon(c, {row.Right() - 26, row.y, 22, row.h}, Icon::ChevronRight, it.enabled ? theme::TextDim : theme::TextFaint);
        } else if (!it.shortcut.empty()) {
            ts.h = ui::HAlign::Right;
            ts.color = theme::TextFaint;
            p.Text(row.Inset(10, 0, 10, 0), it.shortcut, ts);
        }
        // (開いたフレームのものは除く: 素早いクリックやタッチパッドのタップ - 1 フレームで押して離す -
        // だと、開いた同じ離しで、マウスの下に来た項目を選んでしまう)
        if (b.clicked && !fresh) clicked = static_cast<int>(i);
        y += kItemH;
    }
    c.PopId();
    if (scrolls) EndScroll(c, "menu_scroll", view, content);
    return clicked;
}

}  // namespace

int MenuPopup(ui::Context& c, Popup& popup, const std::vector<MenuItem>& items, float width) {
    if (!popup.open) return -1;
    const auto& in = c.In();
    const Rect box = MenuRect(c, popup, items, width);

    const bool fresh = popup.fresh;
    popup.fresh = false;
    if (!fresh && (in.pressed[0] || in.pressed[1]) && !box.Contains(in.mouseX, in.mouseY)) {
        popup.open = false;
        c.RequestRedraw();
        return -1;
    }
    if (c.KeyPressed(ui::Key::Escape)) {
        popup.open = false;
        c.RequestRedraw();
        return -1;
    }

    c.BeginPopup();
    const int clicked = MenuBox(c, box, items, fresh);
    c.EndPopup();
    if (clicked >= 0) {
        popup.open = false;
        c.RequestRedraw();
    } else {
        c.BlockInputUnder(box);  // (次のフレーム: この下のボタンは、リストへのクリックを受けない)
    }
    return clicked;
}

namespace {
const wchar_t* KeyName(ui::Key k) {
    switch (k) {
        case ui::Key::Delete: return L"Delete";
        case ui::Key::Backspace: return L"Backspace";
        case ui::Key::Enter: return L"Enter";
        case ui::Key::F2: return L"F2";
        case ui::Key::F5: return L"F5";
        case ui::Key::A: return L"A";
        case ui::Key::C: return L"C";
        case ui::Key::D: return L"D";
        case ui::Key::E: return L"E";
        case ui::Key::F: return L"F";
        case ui::Key::Q: return L"Q";
        case ui::Key::W: return L"W";
        case ui::Key::N: return L"N";
        case ui::Key::O: return L"O";
        case ui::Key::P: return L"P";
        case ui::Key::S: return L"S";
        case ui::Key::V: return L"V";
        case ui::Key::X: return L"X";
        case ui::Key::Y: return L"Y";
        case ui::Key::Z: return L"Z";
        case ui::Key::J: return L"J";
        case ui::Key::M: return L"M";
        case ui::Key::T: return L"T";
        case ui::Key::Space: return L"Space";
        default: return L"";
    }
}
}  // namespace

std::wstring ShortcutText(const Action& a) {
    if (a.key == ui::Key::None) return {};
    std::wstring s;
    if (a.ctrl) s += L"Ctrl+";
    if (a.shift) s += L"Shift+";
    return s + KeyName(a.key);
}

void ActionMenu(ui::Context& c, Popup& popup, const std::vector<Action>& actions) {
    if (!popup.open) return;
    Popup* pp = &popup;
    const std::vector<Action>* list = &actions;
    c.AddOverlay([&c, pp, list] {
        Popup& pop = *pp;
        const auto& in = c.In();
        const Rect& vp = c.Viewport();
        std::vector<PickItem> items;
        items.reserve(list->size());
        for (const Action& a : *list) items.push_back({a.label, a.folder, a.separator});

        // 今開いているメニュー: 最初のものと、`sub` の各フォルダーの分 (追加, 追加/3D オブジェクト ...)。
        struct Level {
            std::wstring folder;
            std::vector<MenuLevelRow> rows;
            std::vector<MenuItem> shown;
            Rect box;
        };
        std::vector<Level> levels;
        auto build = [&](std::wstring folder) {
            Level l;
            l.folder = std::move(folder);
            l.rows = MenuLevel(items, l.folder);
            float width = 220;
            for (const MenuLevelRow& r : l.rows) {
                MenuItem mi;
                mi.label = r.label;
                mi.separator = r.separator;
                mi.submenu = r.isFolder;
                if (!r.isFolder && !r.separator) {
                    const Action& a = (*list)[static_cast<size_t>(r.item)];
                    mi.shortcut = ShortcutText(a);
                    mi.enabled = a.enabled && static_cast<bool>(a.run);
                }
                width = std::max(width, c.P().TextWidth(mi.label, theme::FontSize) + c.P().TextWidth(mi.shortcut, theme::FontSize) + 72);
                l.shown.push_back(std::move(mi));
            }
            l.box = {0, 0, width, 0};
            return l;
        };
        levels.push_back(build({}));
        for (size_t start = 0; start < pop.sub.size();) {
            const size_t slash = pop.sub.find(L'/', start);
            const size_t end = slash == std::wstring::npos ? pop.sub.size() : slash;
            Level l = build(pop.sub.substr(0, end));
            if (l.rows.empty()) break;  // (もうないフォルダー)
            levels.push_back(std::move(l));
            start = end + 1;
        }
        // それぞれの位置: 最初のものは開いた所。次のものは、前のメニューのフォルダーの行の横
        // (右に場所がなければ左)。ウィンドウの中に収める (MenuRect)。
        Popup at;
        at.x = pop.x;
        at.y = pop.y;
        for (size_t k = 0; k < levels.size(); ++k) {
            Level& l = levels[k];
            if (k > 0) {
                const Level& before = levels[k - 1];
                float y = before.box.y + kPad;  // (MenuBox が描くままの行。スクロールしていない)
                at.y = before.box.y;
                for (size_t i = 0; i < before.rows.size(); ++i) {
                    if (before.rows[i].isFolder && before.rows[i].path == l.folder) at.y = y - kPad;
                    y += before.shown[i].separator ? kSepH : kItemH;
                }
                at.x = before.box.Right() - 3;
                if (at.x + l.box.w > vp.Right() - 4) at.x = std::max(vp.x + 4, before.box.x - l.box.w + 3);
            }
            l.box = MenuRect(c, at, l.shown, l.box.w);
        }

        const bool fresh = pop.fresh;
        pop.fresh = false;
        const bool inside = std::any_of(levels.begin(), levels.end(), [&](const Level& l) { return l.box.Contains(in.mouseX, in.mouseY); });
        if (!fresh && (in.pressed[0] || in.pressed[1]) && !inside) {
            pop.open = false;
            c.RequestRedraw();
            return;
        }
        if (c.KeyPressed(ui::Key::Escape)) {
            // 最後に開いたメニューが閉じる (最初のメニューなら、全部)。
            if (levels.size() <= 1) {
                pop.open = false;
            } else {
                pop.sub = levels[levels.size() - 2].folder;
            }
            c.RequestRedraw();
            return;
        }

        const bool was = c.InputEnabled();
        c.SetInputEnabled(true);
        c.BeginPopup();
        int picked = -1;
        std::wstring sub = levels.back().folder;
        for (size_t k = 0; k < levels.size(); ++k) {
            const Level& l = levels[k];
            int openRow = -1;
            if (k + 1 < levels.size()) {
                for (size_t i = 0; i < l.rows.size(); ++i) {
                    if (l.rows[i].isFolder && l.rows[i].path == levels[k + 1].folder) openRow = static_cast<int>(i);
                }
            }
            c.PushId(static_cast<uint64_t>(k));
            int hovered = -1;
            const int clicked = MenuBox(c, l.box, l.shown, fresh, openRow, &hovered);
            c.PopId();
            // 行の上のマウス: フォルダーのメニューはその横に開く。別の行なら、これより後のメニューを閉じる。
            if (hovered >= 0) {
                const MenuLevelRow& r = l.rows[static_cast<size_t>(hovered)];
                sub = r.isFolder ? r.path : l.folder;
            }
            if (clicked >= 0) {
                const MenuLevelRow& r = l.rows[static_cast<size_t>(clicked)];
                if (r.isFolder) {
                    sub = r.path;
                } else if (!r.separator) {
                    picked = r.item;
                }
            }
        }
        c.EndPopup();
        c.SetInputEnabled(was);
        if (picked < 0) {
            for (const Level& l : levels) c.BlockInputUnder(l.box);  // (次のフレーム: 下のボタンはメニューへのクリックを受けない)
        }
        if (sub != pop.sub) {
            pop.sub = std::move(sub);
            c.RequestRedraw();
        }
        if (picked >= 0 && static_cast<size_t>(picked) < list->size()) {
            pop.open = false;
            c.RequestRedraw();
            const auto run = (*list)[static_cast<size_t>(picked)].run;  // コピー: 実行するとリストが作り直されることがある
            if (run) run();
        }
    });
}

int PickerPopup(ui::Context& c, Popup& popup, std::string_view idStr, std::string& search, std::span<const PickRow> rows, float width,
                float rowHeight, const std::function<ID2D1Bitmap*(size_t row, float size)>& picture) {
    if (!popup.open) return -1;
    auto& p = c.P();
    const auto& in = c.In();
    constexpr float kSearchH = 38.f;
    const float kRowH = std::max(26.f, rowHeight);
    const float listH = kRowH * static_cast<float>(std::clamp<size_t>(rows.size(), 1, kRowH > 30.f ? 7 : 10));
    const float h = kPad * 2 + kSearchH + listH;
    const Rect& vp = c.Viewport();
    const Rect box{std::clamp(popup.x, vp.x + 4, std::max(vp.x + 4, vp.Right() - width - 4)),
                   std::clamp(popup.y, vp.y + 4, std::max(vp.y + 4, vp.Bottom() - h - 4)), width, h};
    c.PushId(idStr);
    const ui::Id searchId = c.MakeId("search");
    auto close = [&] {
        popup.open = false;
        if (c.Focused() == searchId) c.ClearFocus();
        c.RequestRedraw();
    };
    const bool fresh = popup.fresh;
    popup.fresh = false;
    if (fresh) c.FocusText(searchId, Utf8ToWide(search), true);
    if ((!fresh && (in.pressed[0] || in.pressed[1]) && !box.Contains(in.mouseX, in.mouseY)) || c.KeyPressed(ui::Key::Escape)) {
        close();
        c.PopId();
        return -1;
    }
    const bool enter = c.KeyPressed(ui::Key::Enter);

    c.BeginPopup();
    DrawSurface(c, box, Surface::Popup, 6.f);
    TextField(c, "search", {box.x + kPad + 2, box.y + kPad + 4, box.w - kPad * 2 - 4, kSearchH - 10}, search, Tr(L"検索"));
    const Rect list{box.x + kPad, box.y + kPad + kSearchH, box.w - kPad * 2, listH};
    int clicked = -1;
    if (rows.empty()) {
        ui::TextStyle ts;
        ts.size = 12;
        ts.color = theme::TextFaint;
        p.Text(list.Inset(10, 0, 10, 0), Tr(L"見つかりません。"), ts);
    }
    const float content = kRowH * static_cast<float>(rows.size());
    const float off = BeginScroll(c, "list", list, content);
    for (size_t i = 0; i < rows.size(); ++i) {
        const Rect row{list.x, list.y + kRowH * static_cast<float>(i) - off, list.w - (content > list.h ? 12.f : 0.f), kRowH};
        if (row.Bottom() < list.y || row.y > list.Bottom()) continue;
        c.PushId(static_cast<uint64_t>(i));
        const auto b = c.ButtonBehavior(c.MakeId("row"), row);
        c.PopId();
        DrawRow(c, row, {false, b.hovered, true});
        const PickRow& it = rows[i];
        float x = row.x + 8;
        const float picSize = kRowH - 6.f;
        ID2D1Bitmap* bitmap = picture ? picture(i, picSize) : nullptr;
        if (bitmap) {
            DrawThumbnail(c, {x, row.y + 3.f, picSize, picSize}, bitmap);
            x += picSize + 6.f;
        } else if (it.hasIcon) {
            const float iconW = kRowH > 30.f ? picSize : 18.f;
            DrawIcon(c, {x, row.y, iconW, row.h}, it.icon, it.icon == Icon::Folder ? theme::Folder : theme::TextDim);
            x += iconW + 4.f;
        }
        ui::TextStyle ts;
        ts.size = theme::FontSize;
        ts.color = theme::Text;
        const float detailW = it.detail.empty() ? 0.f : std::min(row.w * 0.45f, p.TextWidth(it.detail, 11) + 8);
        p.Text({x, row.y, row.Right() - x - detailW - 6, row.h}, it.name, ts);
        if (detailW > 0) {
            ts.size = 11;
            ts.color = theme::TextFaint;
            ts.h = ui::HAlign::Right;
            p.Text({row.Right() - detailW - 6, row.y, detailW, row.h}, it.detail, ts);
        }
        // (開いたフレームのものは除く: 素早いクリックやタッチパッドのタップ - 1 フレームで押して離す -
        // だと、開いた同じ離しで、マウスの下に来た項目を選んでしまう)
        if (b.clicked && !fresh) clicked = static_cast<int>(i);
    }
    EndScroll(c, "list", list, content);
    // Enter は、入力した文字で見つかった最初の行を選ぶ。何も入力していなければ閉じるだけ: その
    // ときの最初の行は単にリストの先頭だから (参照の "(なし)" - Enter で閉じると消えてしまう)。
    if (clicked < 0 && enter && !rows.empty() && !search.empty()) clicked = 0;
    if (clicked < 0 && enter && search.empty()) close();
    if (clicked >= 0) close();
    c.EndPopup();
    if (popup.open) c.BlockInputUnder(box);  // (次のフレーム: 下のボタンはリストへのクリックを受けない)
    c.PopId();
    return clicked;
}

void ActionPicker(ui::Context& c, Popup& popup, PickerState& state, const std::vector<Action>& actions, std::wstring title, float width) {
    if (!popup.open) return;
    Popup* pp = &popup;
    PickerState* sp = &state;
    const std::vector<Action>* list = &actions;
    c.AddOverlay([&c, pp, sp, list, title = std::move(title), width] {
        Popup& pop = *pp;
        PickerState& st = *sp;
        auto& p = c.P();
        const auto& in = c.In();
        const bool inputWas = c.InputEnabled();
        c.SetInputEnabled(true);
        c.BeginPopup();
        constexpr float kHeadH = 34.f, kSearchH = 38.f, kRowH = 26.f, kIndent = 16.f;
        // 何を表示していても高さは同じ (フォルダーを開閉したり、入力したりしても、パネルが動かない)。
        const Rect& vp = c.Viewport();
        const float listH = std::clamp(vp.h - 8 - kPad * 2 - kHeadH - kSearchH, kRowH * 3, kRowH * 14);
        const float h = kPad * 2 + kHeadH + kSearchH + listH;
        const Rect box{std::clamp(pop.x, vp.x + 4, std::max(vp.x + 4, vp.Right() - width - 4)),
                       std::clamp(pop.y, vp.y + 4, std::max(vp.y + 4, vp.Bottom() - h - 4)), width, h};
        c.PushId("action_picker");
        const ui::Id searchId = c.MakeId("search");
        bool closing = false;
        auto close = [&] {
            pop.open = false;
            if (c.Focused() == searchId) c.ClearFocus();
            c.RequestRedraw();
            closing = true;
        };
        const bool fresh = pop.fresh;
        pop.fresh = false;
        if (fresh) {
            // 開いたとき: 検索は空にする (前回入力した文字だとリストの大半が隠れる)。フォルダーは
            // 閉じたときのままで、動かした位置もそのまま。
            st.search.clear();
            st.dragging = false;
            c.FocusText(searchId, L"", true);
            if (st.placed) {
                pop.x = st.x;
                pop.y = st.y;
            }
        }
        if ((!fresh && (in.pressed[0] || in.pressed[1]) && !box.Contains(in.mouseX, in.mouseY)) || c.KeyPressed(ui::Key::Escape)) close();
        const bool enter = c.KeyPressed(ui::Key::Enter);
        int run = -1;
        if (!closing) {
            DrawSurface(c, box, Surface::Popup, 6.f);
            // 上の部分: つかむ所と、何のためのものか、閉じる ×。つかんでドラッグすると、パネルが動く
            // (ウィンドウの中に収める: 上の箱は毎フレーム押し込まれる)。
            const Rect top{box.x, box.y, box.w - kPad - 34, kPad + kHeadH};
            const auto grab = c.ButtonBehavior(c.MakeId("top"), top);
            if (grab.held) {
                if (!st.dragging) {
                    st.dragging = true;
                    st.grabX = in.mouseX - box.x;
                    st.grabY = in.mouseY - box.y;
                }
                pop.x = in.mouseX - st.grabX;
                pop.y = in.mouseY - st.grabY;
                st.x = pop.x;
                st.y = pop.y;
                st.placed = true;
                c.RequestRedraw();
            } else {
                st.dragging = false;
            }
            DrawIcon(c, {box.x + kPad + 4, box.y + kPad, 16, kHeadH}, Icon::Grip, grab.hovered || grab.held ? theme::TextDim : theme::TextFaint);
            ui::TextStyle head;
            head.size = 12;
            head.color = theme::TextDim;
            p.Text({box.x + kPad + 24, box.y + kPad, box.w - kPad * 2 - 64, kHeadH}, title, head);
            if (IconButton(c, "close", {box.Right() - kPad - 30, box.y + kPad + 3, 28, 28}, Icon::Close)) close();
        }
        if (!closing) {
            TextField(c, "search", {box.x + kPad + 2, box.y + kPad + kHeadH, box.w - kPad * 2 - 4, kSearchH - 10}, st.search, Tr(L"検索"));
            // 行: フォルダー (開 / 閉) と、その中のアクション (BuildPickTree)。
            std::vector<PickItem> items;
            std::vector<size_t> index;  // items[i] は actions[index[i]]
            for (size_t i = 0; i < list->size(); ++i) {
                const Action& a = (*list)[i];
                if (a.separator) continue;
                items.push_back({a.label, a.folder});
                index.push_back(i);
            }
            const std::wstring search = Utf8ToWide(st.search);
            const std::vector<PickTreeRow> rows = BuildPickTree(items, search, st.open);
            const Rect listR{box.x + kPad, box.y + kPad + kHeadH + kSearchH, box.w - kPad * 2, listH};
            if (rows.empty()) {
                ui::TextStyle ts;
                ts.size = 12;
                ts.color = theme::TextFaint;
                p.Text({listR.x + 10, listR.y, listR.w - 20, kRowH}, Tr(L"見つかりません。"), ts);
            }
            const float content = kRowH * static_cast<float>(rows.size());
            const float off = BeginScroll(c, "list", listR, content);
            std::wstring toggle;
            for (size_t i = 0; i < rows.size(); ++i) {
                const PickTreeRow& r = rows[i];
                const Rect row{listR.x, listR.y + kRowH * static_cast<float>(i) - off, listR.w - (content > listR.h ? 12.f : 0.f), kRowH};
                if (row.Bottom() < listR.y || row.y > listR.Bottom()) continue;
                const Action* a = r.isFolder ? nullptr : &(*list)[index[static_cast<size_t>(r.item)]];
                const bool usable = r.isFolder || (a->enabled && static_cast<bool>(a->run));
                c.PushId(static_cast<uint64_t>(i));
                const auto b = usable ? c.ButtonBehavior(c.MakeId("row"), row) : ui::Context::ButtonResult{};
                c.PopId();
                DrawRow(c, row, {false, b.hovered, true});
                float x = row.x + 6 + kIndent * static_cast<float>(r.depth);
                ui::TextStyle ts;
                ts.size = theme::FontSize;
                ts.color = usable ? theme::Text : theme::TextFaint;
                if (r.isFolder) {
                    DrawIcon(c, {x, row.y, 16, row.h}, r.open ? Icon::ChevronDown : Icon::ChevronRight, theme::TextDim);
                    x += 18;
                    DrawIcon(c, {x, row.y, 18, row.h}, Icon::Folder, theme::Folder);
                    x += 22;
                    const std::wstring count = std::to_wstring(r.count);
                    const float countW = p.TextWidth(count, 11) + 10;
                    p.Text({x, row.y, row.Right() - x - countW - 6, row.h}, r.label, ts);
                    ui::TextStyle cs;
                    cs.size = 11;
                    cs.color = theme::TextFaint;
                    cs.h = ui::HAlign::Right;
                    p.Text({row.Right() - countW - 6, row.y, countW, row.h}, count, cs);
                    if (b.clicked && !fresh) toggle = r.path;
                } else {
                    // フォルダーの中: フォルダーの名前の下 (▸ と絵の先)。一番上: 端。
                    if (r.depth > 0) x += 40 - kIndent;
                    p.Text({x + 4, row.y, row.Right() - x - 10, row.h}, r.label, ts);
                    // (開いたフレームのものは除く: 素早いクリックだと、下に来た行を選んでしまう)
                    if (b.clicked && !fresh) run = static_cast<int>(index[static_cast<size_t>(r.item)]);
                }
            }
            EndScroll(c, "list", listR, content);
            // フォルダーをクリックした: 開閉する (検索中は、見つかったものを含むフォルダーが全部開く)。
            if (!toggle.empty() && search.empty()) {
                if (!st.open.erase(toggle)) st.open.insert(toggle);
                c.RequestRedraw();
            }
            // Enter: 入力した文字で見つかった、使える最初のもの。何も入力していなければ閉じるだけ。
            if (run < 0 && enter && !search.empty()) {
                for (const PickTreeRow& r : rows) {
                    if (r.isFolder) continue;
                    const Action& a = (*list)[index[static_cast<size_t>(r.item)]];
                    if (a.enabled && a.run) {
                        run = static_cast<int>(index[static_cast<size_t>(r.item)]);
                        break;
                    }
                }
            }
            if (run < 0 && enter && search.empty()) close();
            if (run >= 0) close();
        }
        c.EndPopup();
        if (pop.open) c.BlockInputUnder(box);  // (次のフレーム: 下のボタンはパネルへのクリックを受けない)
        c.PopId();
        c.SetInputEnabled(inputWas);
        if (run >= 0) {
            const auto fn = (*list)[static_cast<size_t>(run)].run;  // コピー: 実行するとリストが作り直されることがある
            if (fn) fn();
        }
    });
}

namespace {
struct DragState {
    bool active = false;
    DragThing thing;
    bool accepted = false;
    // 別のウィンドウの上 (SetDragElsewhere を見る): そのものをコピーして、そのウィンドウのフレームの間持っておく。
    const ui::Context* elsewhere = nullptr;
    float x = 0, y = 0;
    bool released = false;
    DragThing elsewhereThing;
};
DragState& Drag() {
    static DragState d;
    return d;
}
}  // namespace

void SetDragThing(DragThing thing) {
    Drag().active = true;
    Drag().thing = std::move(thing);
}

void EndDragThing(ui::Context& c) {
    c.AddOverlay([] {
        Drag().active = false;
        Drag().thing = {};
    });
}

const DragThing* DraggedThing() { return Drag().active ? &Drag().thing : nullptr; }

DropHover HoverDrop(ui::Context& c, const Rect& r, const std::function<bool(const DragThing&)>& accepts) {
    DragState& d = Drag();
    if (d.elsewhere == &c) {
        // 別のウィンドウでドラッグして、これの上に来た。
        const bool over = r.Contains(d.x, d.y) && c.CurrentClip().Contains(d.x, d.y);
        if (!over || (accepts && !accepts(d.elsewhereThing))) return {};
        const DropHover h{&d.elsewhereThing, d.released, d.x, d.y};  // (elsewhereThing は次のドラッグまで有効)
        if (d.released) {
            d.released = false;
            d.elsewhere = nullptr;
        }
        return h;
    }
    const DragThing* t = DraggedThing();
    const bool released = c.MouseReleased();
    // (ボタンを押している間か、離した直後だけ: パネルがなくなったドラッグは何も残さない)
    if (!t || (!c.In().down[0] && !released) || !c.IsHovered(r) || (accepts && !accepts(*t))) return {};
    Drag().accepted = true;
    c.RequestRedraw();
    return {t, released, c.In().mouseX, c.In().mouseY};
}

const DragThing* DropTarget(ui::Context& c, const Rect& r, const std::function<bool(const DragThing&)>& accepts) {
    const DropHover h = HoverDrop(c, r, accepts);
    if (!h.thing) return nullptr;
    c.P().StrokeRoundRect(r.Inset(-1), theme::Radius, theme::Accent, 2.f);
    return h.released ? h.thing : nullptr;  // その上で離した
}

bool TakeDragAccepted() {
    const bool a = Drag().accepted;
    Drag().accepted = false;
    return a;
}

void SetDragElsewhere(const ui::Context* target, float x, float y, bool released) {
    DragState& d = Drag();
    d.elsewhere = target;
    d.x = x;
    d.y = y;
    d.released = target && released;
    if (target && d.active) d.elsewhereThing = d.thing;
}

const ui::Context* DragElsewhereTarget() { return Drag().elsewhere; }

void EndDragFrame(ui::Context& c) {
    DragState& d = Drag();
    if (d.elsewhere == &c && d.released) {
        d.elsewhere = nullptr;
        d.released = false;
    }
}

Rect BeginModal(ui::Context& c, float width, float height, std::wstring_view title) {
    auto& p = c.P();
    const Rect& vp = c.Viewport();
    p.FillRect(vp, theme::Dim);
    width = std::min(width, vp.w - 32);
    height = std::min(height, vp.h - 32);
    const Rect box{vp.x + (vp.w - width) * 0.5f, vp.y + (vp.h - height) * 0.5f, width, height};
    p.Shadow(box, 8, theme::Shadow, 28);
    DrawSurface(c, box, Surface::Panel, 8.f);
    // 盛り上がった帯の上のタイトル。ウィンドウ自身のタイトルバーのよう。
    const theme::Gradient tg = theme::Raised(theme::PanelHeader);
    p.FillRoundRectGradient({box.x + 1, box.y + 1, box.w - 2, 48}, 7.f, tg.top, tg.bottom);
    p.FillRect({box.x + 1, box.y + 30, box.w - 2, 19}, tg.bottom);  // 帯の下の角は四角
    TopLight(p, box, 8.f, theme::Highlight());
    Separator(c, box.x + 1, box.y + 49, box.w - 2);
    ui::TextStyle ts;
    ts.size = 17;
    ts.bold = true;
    ts.color = theme::Text;
    p.Text({box.x + 24, box.y + 9, box.w - 48, 32}, title, ts);
    return box.Inset(24, 58, 24, 20);
}

}  // namespace rm::editor::w
