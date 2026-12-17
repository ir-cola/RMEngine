// つなぎ ドット絵 × 2D (docs/NEXT_DESIGN.md 8-b): ゲームの設定に「ドットの画面」(GameSettingInfo、2D のゲームだけ) を足し、
// ゲーム制作 × 2D の口 kPixelView2DPoint に答える (計算はプラグイン「ドット絵」の PixelMath)。

#include "rm_engine/pixel_art_x_2d/runtime/Register.h"

#include "rm_engine/game_production/runtime/GameSettingParts.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/PixelView2D.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/pixel_art/runtime/PixelMath.h"
#include "rm_engine/pixel_art_x_2d/runtime/PixelScreen.h"

#include <algorithm>

namespace rm::pixel_art_x_2d {

std::optional<game_x_2d::PixelView2D> PixelViewOf(const PixelScreen& s, const game_x_2d::PixelView2DAsk& ask) {
    if (!s.enabled || ask.area.w <= 0 || ask.area.h <= 0 || ask.camera.zoom <= 0) return std::nullopt;
    game_x_2d::PixelView2D v;
    // 分けた画面の 1 つなら、画面全体のうちのその分だけのピクセル数。
    v.width = pixel_art::PartPixels(s.width, ask.area.w, ask.screen.w);
    v.height = pixel_art::PartPixels(s.height, ask.area.h, ask.screen.h);
    const pixel_art::Placement place =
        pixel_art::PlaceScaled(v.width, v.height, {ask.area.x, ask.area.y, ask.area.w, ask.area.h}, ask.pixelsPerDip, s.fit == PixelFit::Integer);
    if (place.dest.w <= 0 || place.dest.h <= 0) return std::nullopt;
    v.dest = {place.dest.x, place.dest.y, place.dest.w, place.dest.h};
    // 同じ高さを見る (カメラ (2D) の「見える大きさ」が小さな画面の高さに映る)。1 単位 = 小さな画面の zoom ピクセル。
    v.camera = ask.camera;
    float zoom = ask.camera.zoom * static_cast<float>(v.height) / ask.area.h;
    const float ppu = std::max(s.pixelsPerUnit, 1e-3f);
    if (s.uniformPixels) zoom = ppu * pixel_art::UniformTexels(zoom / ppu);
    v.camera.zoom = std::clamp(zoom, 1e-3f, space2d::kMaxZoom);
    if (s.snap) {
        v.snap = 1.f / v.camera.zoom;  // (小さな画面の 1 ピクセルの長さ)
        v.camera.center = {pixel_art::SnapCenter(v.camera.center.x, v.snap, v.width), pixel_art::SnapCenter(v.camera.center.y, v.snap, v.height)};
    }
    return v;
}

void NewSpriteFor(const PixelScreen& s, game_x_2d::Sprite& sprite) {
    if (!s.enabled) return;
    sprite.crisp = true;
    sprite.pixelsPerUnit = s.pixelsPerUnit;
}

void NewCameraFor(const PixelScreen& s, game_x_2d::Camera2D& camera) {
    if (!s.enabled || !(s.pixelsPerUnit > 0) || s.height <= 0) return;
    camera.size = static_cast<float>(s.height) / (2.f * s.pixelsPerUnit);
}

namespace {

std::optional<game_x_2d::PixelView2D> MakePixelView(const game_x_2d::PixelView2DAsk& ask) {
    const PixelScreen* s = ask.settings ? ask.settings->parts.Get<PixelScreen>() : nullptr;
    return s ? PixelViewOf(*s, ask) : std::nullopt;
}

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    static const game_production::GameSettingInfo kScreen{&reflect::TypeOf<PixelScreen>, "2d"};
    registry.Contribute(game_production::kGameSettingPoint, kScreen);
    static const game_x_2d::PixelView2DInfo kView{&MakePixelView};
    registry.Contribute(game_x_2d::kPixelView2DPoint, kView);
}

}  // namespace rm::pixel_art_x_2d

RM_RUNTIME_ENTRY(rm_engine, pixel_art_x_2d, rm::pixel_art_x_2d::RegisterRuntime)
