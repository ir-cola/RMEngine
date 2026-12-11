#include "rm_engine/vehicles/runtime/Register.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/vehicles/runtime/ScriptVehicle.h"
#include "rm_engine/vehicles/runtime/Vehicle.h"
#include "rm_engine/vehicles/runtime/VehicleWorld.h"

// rmgen --builtin rm_engine/vehicles が scripts/ から作る (src/RM.ScriptTemplates.targets)。
extern "C" const RmModule* rm_builtin_scripts__rm_engine__vehicles(const RmApi* api);

namespace rm::vehicles {

void RegisterRuntime(RuntimeRegistry& registry) {
    // 部品「乗り物」: データだけ - システムが固定の刻みごとに読む。
    static const game_production::ComponentInfo kVehicle{.type = &reflect::TypeOf<Vehicle>, .space = "3d", .folder = "乗り物"};
    registry.Contribute(game_production::kComponentPoint, kVehicle);
    // 物理 (order 0) の前に乗り物を作って入力を渡し、後で様子とタイヤの見た目を書く。
    static const game_production::SystemInfo kBefore{"乗り物", game_production::SystemPhase::Fixed, -1, &RunVehiclesBefore};
    registry.Contribute(game_production::kSystemPoint, kBefore);
    static const game_production::SystemInfo kAfter{"乗り物 (後)", game_production::SystemPhase::Fixed, 1, &RunVehiclesAfter};
    registry.Contribute(game_production::kSystemPoint, kAfter);
    // スクリプト: rm::Vehicle (sdk/RMVehicle.h)。
    registry.Contribute(game_production::kScriptApiPoint, ScriptVehiclePart());
    // テンプレートのスクリプト: 乗り物の操作。テンプレートの版: 中身を変えたら上げる (「自分のスクリプトにする」で写したものの先頭に書く)。
    static const game_production::BuiltinScriptsInfo kScripts{&rm_builtin_scripts__rm_engine__vehicles, "1", "乗り物"};
    registry.Contribute(game_production::kBuiltinScriptsPoint, kScripts);
}

}  // namespace rm::vehicles

RM_RUNTIME_ENTRY(rm_engine, vehicles, rm::vehicles::RegisterRuntime)
