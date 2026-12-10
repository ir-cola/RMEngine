#include "rm_engine/game_ui_x_3d/editor/Connector.h"

#include "editor/lang/Lang.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/game_ui_x_3d/runtime/WorldUi.h"
#include "rm_engine/game_ui_x_3d/runtime/WorldUiDraw.h"
#include "rm_engine/space3d/runtime/Transform.h"

namespace rm::game_ui_x_3d {

namespace {

using editor::TrKey;
using editor::TrU8;
using game_production::AddComponentTo;
using game_production::Scene;

// 名札と HP バー: 400 x 120 のキャンバス (1 単位 0.005 m = 2 m x 0.6 m)。親の物の 2 m 上に、下の真ん中で付く。
int MakeWorldUi(Scene& scene, int parent, size_t index) {
    const int id = scene.Create(TrU8("3D の世界の UI"), parent, index);
    if (auto* t = AddComponentTo<space3d::Transform>(scene, id)) t->position = {0, 2, 0};
    if (auto* c = AddComponentTo<game_ui::UiCanvas>(scene, id)) {
        c->reference = {400, 120};
        c->navigation = false;  // (キーとパッドで選ぶのは画面の UI だけ)
    }
    AddComponentTo<UiWorld>(scene, id);
    const int name = scene.Create(TrU8("名前"), id);
    if (auto* r = AddComponentTo<game_ui::UiRect>(scene, name)) {
        r->anchor = game_ui::UiAnchor::StretchTop;
        r->pivot = {0.5f, 0};
        r->size = {0, 64};
    }
    if (auto* t = AddComponentTo<game_ui::UiText>(scene, name)) {
        t->text = TrU8("名前");
        t->size = 44;
        t->bold = true;
        t->outline = 3;
    }
    const int bar = scene.Create(TrU8("HP"), id);
    if (auto* r = AddComponentTo<game_ui::UiRect>(scene, bar)) {
        r->anchor = game_ui::UiAnchor::StretchBottom;
        r->pivot = {0.5f, 1};
        r->size = {-40, 36};
        r->position = {0, -8};
    }
    if (auto* b = AddComponentTo<game_ui::UiBar>(scene, bar)) b->fill = {0.85f, 0.25f, 0.25f, 1};
    return id;
}

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    // 階層の 追加 ▸ UI ▸ 3D の世界の UI (選んでいる物の子に: 一緒に動く)。
    static const game_production::CreateItemInfo kItem{.label = TrKey(L"3D の世界の UI"), .folder = L"UI", .make = &MakeWorldUi, .child = true};
    registry.Contribute(game_production::kCreateItemPoint, kItem);
    // 板を描く (シーンビュー・ゲームビュー。書き出したゲームは自分のものを登録する: WorldUiDraw.cpp)。
    registry.Contribute(game_x_3d::kWorldDrawPoint, WorldDrawPart());
}

}  // namespace rm::game_ui_x_3d
