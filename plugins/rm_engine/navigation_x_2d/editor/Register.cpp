#include "rm_engine/navigation_x_2d/editor/Register.h"

#include "editor/lang/Lang.h"
#include "rm_engine/game_production/editor/SceneView.h"
#include "rm_engine/game_x_2d/editor/SceneTool2D.h"
#include "rm_engine/game_x_navigation/editor/NavPreview.h"
#include "rm_engine/game_x_navigation/editor/NavTab.h"
#include "rm_engine/game_x_navigation/runtime/NavScene.h"
#include "rm_engine/navigation_x_2d/editor/PolygonTool.h"

namespace rm::navigation_x_2d {

namespace {

using editor::TrKey;

constexpr float kAlpha = 0.28f;  // 塗りの濃さ

// 焼いたナビメッシュ 2D の面を、エリアの種類の色で塗る (「ナビ」タブの「シーンビューで面を塗る」)。
void FillNav(editor::SoftwareHost& host, const game_production::Scene& scene, std::span<const int>, std::vector<space2d::Fill2D>& out) {
    if (!game_x_navigation::FillInSceneView()) return;
    const game_x_navigation::NavSettings* settings = scene.Setting<game_x_navigation::NavSettings>();
    if (!settings) return;
    const game_x_navigation::Worlds worlds = game_x_navigation::WorldsOf(scene);
    for (const game_x_navigation::NavVolume& v : game_x_navigation::Volumes(scene, worlds)) {
        if (!v.flat || !v.active) continue;
        const game_x_navigation::NavPreview* p = game_x_navigation::FindPreview(host, v.volume.baked);
        if (!p || !p->ok) continue;
        for (const navigation::NavPolygon& g : p->polygons) {
            const game_x_navigation::NavAreaKind* kind = game_x_navigation::FindAreaKind(*settings, game_x_navigation::AreaIdOfCode(g.area));
            Color c = kind ? kind->color : game_x_navigation::AreaKindColor(0);
            c.a = kAlpha;
            space2d::Fill2D f;
            f.color = c;
            f.points.reserve(g.points.size());
            for (const Vec3& q : g.points) f.points.push_back(game_x_navigation::FromNav(q));
            out.push_back(std::move(f));
        }
    }
}

}  // namespace

void RegisterEditor(editor::PluginRegistry& registry) {
    static const game_x_2d::SceneFill2DInfo kFill{&FillNav};
    registry.Contribute(game_x_2d::kSceneFill2DPoint, kFill);
    static const game_x_2d::SceneTool2DInfo kPolygon{&CreatePolygonTool};
    registry.Contribute(game_x_2d::kSceneTool2DPoint, kPolygon);
    // 階層の 追加 ▸ ナビ (2D の物)。
    static const game_production::CreateItemInfo kItems[] = {
        {.label = TrKey(L"ナビメッシュ 2D"), .folder = TrKey(L"ナビ"), .make = &game_x_navigation::MakeVolume2D},
        {.label = TrKey(L"ナビのエリア (2D)"), .folder = TrKey(L"ナビ"), .make = &game_x_navigation::MakeArea2D},
        {.label = TrKey(L"ナビの壁 (多角形)"), .folder = TrKey(L"ナビ"), .make = &game_x_navigation::MakeWall2D},
        {.label = TrKey(L"ナビの動く者 (2D)"), .folder = TrKey(L"ナビ"), .make = &game_x_navigation::MakeAgent2D},
        {.label = TrKey(L"マス目の動く者"), .folder = TrKey(L"ナビ"), .make = &game_x_navigation::MakeGridAgent},
        {.label = TrKey(L"つなぎの線 (2D)"), .folder = TrKey(L"ナビ"), .make = &game_x_navigation::MakeLink2D},
        {.label = TrKey(L"ナビの障害物 (2D)"), .folder = TrKey(L"ナビ"), .make = &game_x_navigation::MakeObstacle2D},
        {.label = TrKey(L"横から見るナビ"), .folder = TrKey(L"ナビ"), .make = &game_x_navigation::MakeSideVolume},
        {.label = TrKey(L"横の動く者"), .folder = TrKey(L"ナビ"), .make = &game_x_navigation::MakeSideAgent},
        {.label = TrKey(L"はしご (ナビ)"), .folder = TrKey(L"ナビ"), .make = &game_x_navigation::MakeLadder},
    };
    for (const auto& item : kItems) registry.Contribute(game_production::kCreateItemPoint, item);
}

}  // namespace rm::navigation_x_2d
