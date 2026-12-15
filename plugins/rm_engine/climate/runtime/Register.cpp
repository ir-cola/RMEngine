#include "rm_engine/climate/runtime/Register.h"

#include "rm_engine/climate/runtime/Climate.h"
#include "rm_engine/climate/runtime/ScriptClimate.h"
#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"

#include <algorithm>
#include <cmath>

namespace rm::climate {

namespace {

// システム 気候の時計: Play の間、天気の地域の天気予報の時計を、ゲームの時間 (時間の倍率を掛けた、このフレームの
// 終わりの秒数) にする。天気 (天候 × 気候) を聞く者より先に動く。
void RunClock(game_production::SystemContext& ctx) {
    ClimateMap* map = ctx.scene.Setting<ClimateMap>();
    if (!map) return;
    const double dt = std::isfinite(ctx.dt) ? std::max(static_cast<double>(ctx.dt), 0.0) : 0.0;
    const double time = std::isfinite(ctx.time) ? std::max(ctx.time, 0.0) : 0.0;
    map->clock = time + dt;
}

}  // namespace

void RegisterRuntime(RuntimeRegistry& registry) {
    // シーンの 気候 (エリアの外の気温と湿り気: 2D でも 3D でも)。
    static const game_production::SceneSettingInfo kSettings{.type = &reflect::TypeOf<ClimateSettings>};
    registry.Contribute(game_production::kSceneSettingPoint, kSettings);
    // 気候の地図 (気候のタブで真上から塗る): 今は 3D のシーンだけ。
    static const game_production::SceneSettingInfo kMap{.type = &reflect::TypeOf<ClimateMap>, .space = "3d"};
    registry.Contribute(game_production::kSceneSettingPoint, kMap);
    // 気候エリア: 3D と 2D。
    static const game_production::ComponentInfo kZone{.type = &reflect::TypeOf<ClimateZone>, .space = "3d", .folder = "気候"};
    registry.Contribute(game_production::kComponentPoint, kZone);
    static const game_production::ComponentInfo kZone2D{.type = &reflect::TypeOf<ClimateZone2D>, .space = "2d", .folder = "気候"};
    registry.Contribute(game_production::kComponentPoint, kZone2D);
    // スクリプト: rm::Climate::TemperatureAt ... (sdk/RMClimate.h)。
    registry.Contribute(game_production::kScriptApiPoint, ScriptClimatePart());
    // 天気の地域の時計 (天候 × 気候 のシステム (-1) より前)。
    static const game_production::SystemInfo kClock{"気候の時計", game_production::SystemPhase::Frame, -2, &RunClock};
    registry.Contribute(game_production::kSystemPoint, kClock);
}

}  // namespace rm::climate

RM_RUNTIME_ENTRY(rm_engine, climate, rm::climate::RegisterRuntime)
