#include "rm_engine/game_x_tilemap/editor/Connector.h"

#include "editor/lang/Lang.h"
#include "rm_engine/game_production/editor/ComponentLook.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_x_2d/editor/SceneTool2D.h"
#include "rm_engine/game_x_tilemap/editor/TilePanel.h"
#include "rm_engine/game_x_tilemap/editor/TilePalettePanel.h"
#include "rm_engine/game_x_tilemap/editor/TileTool.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/space2d/runtime/Transform2D.h"

namespace rm::game_x_tilemap {

namespace {

using game_production::AddComponentTo;
using game_production::Scene;

// グリッドの「形」を選び直したとき: マスの大きさをその形のふつうの形に (ひし形 2:1・正六角形)。
void FitCell(const Scene&, const game_production::GameSettings&, int, const reflect::FieldPath&, const void* before, void* after) {
    const TileGrid& was = *static_cast<const TileGrid*>(before);
    TileGrid& now = *static_cast<TileGrid*>(after);
    if (now.shape != was.shape) now.cellSize = UsualCell(now.shape);
}

// 追加 ▸ 2D オブジェクト ▸ タイルマップ: グリッドのエンティティ「タイルマップ」と、その子の層 1 つ「地面」
// (どちらも Transform 2D つき。名前は使っている言語で)。Undo の 1 件 (ゲーム制作が積む)。
int MakeTilemap(Scene& scene, int parent, size_t index) {
    const int grid = scene.Create(editor::TrU8("タイルマップ"), parent, index);
    AddComponentTo<space2d::Transform2D>(scene, grid);
    AddComponentTo<TileGrid>(scene, grid);
    const int ground = scene.Create(editor::TrU8("地面"), grid);
    AddComponentTo<space2d::Transform2D>(scene, ground);
    AddComponentTo<TileLayer>(scene, ground);
    return grid;
}

// 形の決まったタイルマップ (アイソメ・六角)。
template <tilemap::GridShape kShape>
int MakeShaped(Scene& scene, int parent, size_t index) {
    const int grid = MakeTilemap(scene, parent, index);
    if (game_production::SceneEntity* e = scene.Find(grid)) {
        if (game_production::Component* c = e->FindComponent(reflect::TypeOf<TileGrid>().name); c && c->Known()) {
            auto& g = *static_cast<TileGrid*>(c->value.Get());
            g.shape = kShape;
            g.cellSize = UsualCell(kShape);
        }
    }
    return grid;
}

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    // (部品の型と描き手はランタイム側のもの: runtime/Register.cpp。ここはエディターがどう見せ、どう編集するか。)
    using game_production::ComponentLook;
    static const ComponentLook kGrid{.type = &reflect::TypeOf<TileGrid>, .icon = "square", .adjust = &FitCell};
    registry.Contribute(game_production::kComponentLookPoint, kGrid);
    static const ComponentLook kLayer{.type = &reflect::TypeOf<TileLayer>, .icon = "image"};
    registry.Contribute(game_production::kComponentLookPoint, kLayer);
    static const game_production::CreateItemInfo kItem{.label = editor::TrKey(L"タイルマップ"), .folder = editor::TrKey(L"2D オブジェクト"), .make = &MakeTilemap};
    registry.Contribute(game_production::kCreateItemPoint, kItem);
    static const game_production::CreateItemInfo kIso{.label = editor::TrKey(L"タイルマップ (アイソメ)"), .folder = editor::TrKey(L"2D オブジェクト"),
                                                      .make = &MakeShaped<tilemap::GridShape::Isometric>};
    registry.Contribute(game_production::kCreateItemPoint, kIso);
    static const game_production::CreateItemInfo kHex{.label = editor::TrKey(L"タイルマップ (六角)"), .folder = editor::TrKey(L"2D オブジェクト"),
                                                      .make = &MakeShaped<tilemap::GridShape::HexPointy>};
    registry.Contribute(game_production::kCreateItemPoint, kHex);
    // パネル「タイル」: パレットとタイルセットの編集。
    static const game_production::ViewPanelInfo kPanel{"tiles", editor::TrKey(L"タイル"), &CreateTilePanel};
    registry.Contribute(game_production::kViewPanelPoint, kPanel);
    // パネル「タイルパレット」: 置く物を大きな絵で並べて選ぶ。
    static const game_production::ViewPanelInfo kPalette{"tile_palette", editor::TrKey(L"タイルパレット"), &CreateTilePalettePanel};
    registry.Contribute(game_production::kViewPanelPoint, kPalette);
    // 2D のシーンビューの塗る道具 (タイルの層を選んでいるときだけ出る)。
    static const game_x_2d::SceneTool2DInfo kTool{&CreateTileTool};
    registry.Contribute(game_x_2d::kSceneTool2DPoint, kTool);
}

}  // namespace rm::game_x_tilemap
