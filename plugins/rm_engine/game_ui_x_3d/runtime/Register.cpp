#include "rm_engine/game_ui_x_3d/runtime/Register.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_ui/runtime/UiPlace.h"
#include "rm_engine/game_ui_x_3d/runtime/WorldUi.h"

namespace rm::game_ui_x_3d {

void RegisterRuntime(RuntimeRegistry& registry) {
    // 部品 (キャンバスのエンティティに Transform と一緒に付ける)。3D のゲームのとき。
    static const game_production::ComponentInfo kWorld{.type = &reflect::TypeOf<UiWorld>, .space = "3d", .folder = "UI"};
    registry.Contribute(game_production::kComponentPoint, kWorld);
    // ゲーム UI へ: このキャンバスは画面ではなく 3D の世界に置く (画面に描かない・マウスは板の上の点)。
    static const game_ui::UiPlaceInfo kPlace{&OwnsCanvas, &BoardHits};
    registry.Contribute(game_ui::kUiPlacePoint, kPlace);
    // (板を描く物はここに無い: エディターは RegisterEditor、書き出したゲームは WorldUiDraw.cpp の RM_RUNTIME_ENTRY)
}

}  // namespace rm::game_ui_x_3d
