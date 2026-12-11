#include "rm_engine/game_x_navigation/runtime/Register.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_x_navigation/runtime/Components.h"
#include "rm_engine/game_x_navigation/runtime/NavWorld.h"
#include "rm_engine/game_x_navigation/runtime/ScriptNav.h"

namespace rm::game_x_navigation {

void RegisterRuntime(RuntimeRegistry& registry) {
    using game_production::ComponentInfo;
    using game_production::kComponentPoint;
    // 部品: データだけ (焼くのはエディター。ゲームはシステム「ナビ」が焼いた物を読んで歩かせる: docs/NAVIGATION.md 10 章)。
    static const ComponentInfo kVolume{.type = &reflect::TypeOf<NavMeshVolume>, .space = "3d", .folder = "ナビ"};
    registry.Contribute(kComponentPoint, kVolume);
    static const ComponentInfo kGeometry{.type = &reflect::TypeOf<NavGeometry>, .space = "3d", .folder = "ナビ"};
    registry.Contribute(kComponentPoint, kGeometry);
    static const ComponentInfo kArea{.type = &reflect::TypeOf<NavArea>, .space = "3d", .folder = "ナビ"};
    registry.Contribute(kComponentPoint, kArea);
    static const ComponentInfo kAgent{.type = &reflect::TypeOf<NavAgent>, .space = "3d", .folder = "ナビ"};
    registry.Contribute(kComponentPoint, kAgent);
    static const ComponentInfo kLink{.type = &reflect::TypeOf<NavLink>, .space = "3d", .folder = "ナビ"};
    registry.Contribute(kComponentPoint, kLink);
    static const ComponentInfo kObstacle{.type = &reflect::TypeOf<NavObstacle>, .space = "3d", .folder = "ナビ"};
    registry.Contribute(kComponentPoint, kObstacle);
    static const ComponentInfo kCenter{.type = &reflect::TypeOf<NavCenter>, .folder = "ナビ"};
    registry.Contribute(kComponentPoint, kCenter);
    // 2D (Transform 2D の物)。
    static const ComponentInfo kVolume2D{.type = &reflect::TypeOf<NavMeshVolume2D>, .space = "2d", .folder = "ナビ"};
    registry.Contribute(kComponentPoint, kVolume2D);
    static const ComponentInfo kGridAgent{.type = &reflect::TypeOf<NavGridAgent>, .space = "2d", .folder = "ナビ"};
    registry.Contribute(kComponentPoint, kGridAgent);
    static const ComponentInfo kSideVolume{.type = &reflect::TypeOf<NavSideVolume>, .space = "2d", .folder = "ナビ"};
    registry.Contribute(kComponentPoint, kSideVolume);
    static const ComponentInfo kSideAgent{.type = &reflect::TypeOf<NavSideAgent>, .space = "2d", .folder = "ナビ"};
    registry.Contribute(kComponentPoint, kSideAgent);
    static const ComponentInfo kLadder{.type = &reflect::TypeOf<NavLadder>, .space = "2d", .folder = "ナビ"};
    registry.Contribute(kComponentPoint, kLadder);
    static const ComponentInfo kMovingFloor{.type = &reflect::TypeOf<NavMovingFloor>, .space = "2d", .folder = "ナビ"};
    registry.Contribute(kComponentPoint, kMovingFloor);
    // シーンの設定「ナビ」: エージェントの型とエリアの種類 (「ナビ」タブで変える)。
    static const game_production::SceneSettingInfo kSettings{.type = &reflect::TypeOf<NavSettings>};
    registry.Contribute(game_production::kSceneSettingPoint, kSettings);
    // システム「ナビ」(固定の刻み・物理の前): 焼いた物を読む (最初だけ)・費用と通れないエリア・動く者を歩かせる・着いたら NavArrived。
    static const game_production::SystemInfo kSystem{"ナビ", game_production::SystemPhase::Fixed, -10, &RunNavigation};
    registry.Contribute(game_production::kSystemPoint, kSystem);
    // スクリプト: 行き先・止まる・道だけを探す・一番近い点・でたらめな点・エリアの費用 (sdk/RMNav.h)。
    registry.Contribute(game_production::kScriptApiPoint, ScriptNavPart());
    registry.Contribute(game_production::kScriptApiPoint, ScriptNavPart2());
    registry.Contribute(game_production::kScriptApiPoint, ScriptNavPart3());
    registry.Contribute(game_production::kScriptApiPoint, ScriptNavPart4());
}

}  // namespace rm::game_x_navigation

RM_RUNTIME_ENTRY(rm_engine, game_x_navigation, rm::game_x_navigation::RegisterRuntime)
