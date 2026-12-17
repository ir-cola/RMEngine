// つなぎ ドット絵 × 2D のエディターの部分 (docs/NEXT_DESIGN.md 8-b「新しいスプライトの既定」): ゲームの設定の「ドットの画面で描く」が
// オンのゲームで、エディターが新しく足したスプライトとカメラ (2D) を、ドット絵向けの値で始める (計算は runtime/PixelScreen の
// NewSpriteFor / NewCameraFor: 純粋)。前からある物は変えない。

#include "rm_engine/pixel_art_x_2d/editor/Connector.h"

#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/pixel_art_x_2d/runtime/PixelScreen.h"

namespace rm::pixel_art_x_2d {

namespace {

const PixelScreen* ScreenOf(const game_production::GameSettings& settings) { return settings.parts.Get<PixelScreen>(); }

void FillSprite(const game_production::GameSettings& settings, void* value) {
    if (const PixelScreen* s = ScreenOf(settings)) NewSpriteFor(*s, *static_cast<game_x_2d::Sprite*>(value));
}

void FillCamera(const game_production::GameSettings& settings, void* value) {
    if (const PixelScreen* s = ScreenOf(settings)) NewCameraFor(*s, *static_cast<game_x_2d::Camera2D*>(value));
}

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    static const game_production::NewComponentInfo kItems[] = {
        {&reflect::TypeOf<game_x_2d::Sprite>, &FillSprite},
        {&reflect::TypeOf<game_x_2d::Camera2D>, &FillCamera},
    };
    for (const auto& item : kItems) registry.Contribute(game_production::kNewComponentPoint, item);
}

}  // namespace rm::pixel_art_x_2d
