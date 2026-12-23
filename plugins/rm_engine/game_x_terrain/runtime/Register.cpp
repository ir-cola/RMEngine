#include "rm_engine/game_x_terrain/runtime/Register.h"

#include "rm_engine/game_production/runtime/Components.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_x_3d/runtime/Ground.h"
#include "rm_engine/game_x_3d/runtime/WorldMeshes.h"
#include "rm_engine/game_x_terrain/runtime/ScriptTerrain.h"
#include "rm_engine/game_x_terrain/runtime/TerrainDraw.h"
#include "rm_engine/game_x_terrain/runtime/TerrainGround.h"
#include "rm_engine/game_x_terrain/runtime/TerrainRenderer.h"

namespace rm::game_x_terrain {

void RegisterRuntime(RuntimeRegistry& registry) {
    // 部品「地形」(手で足すか、追加 ▸ 3D オブジェクト ▸ 地形)。3D のゲームだけ。
    static const game_production::ComponentInfo kTerrain{.type = &reflect::TypeOf<TerrainRenderer>, .space = "3d", .folder = "3D"};
    registry.Contribute(game_production::kComponentPoint, kTerrain);
    // 描く: シーンビュー・ゲームビュー・プレビュー・真上の地図・書き出したゲーム (ゲーム制作 × 3D の口 world_meshes)。
    static const game_x_3d::WorldMeshesInfo kMeshes{&CreateTerrainMeshes};
    registry.Contribute(game_x_3d::kWorldMeshesPoint, kMeshes);
    // 地面の高さと向き (天候 × 気候の濡れの地図のマス・後でナビ): ゲーム制作 × 3D の口 ground。
    static const game_x_3d::GroundInfo kGround{&AnswerGround, &GroundAnswerStamp};
    registry.Contribute(game_x_3d::kGroundPoint, kGround);
    // スクリプト: 地面の高さと向きと層、地形を変える (sdk/RMTerrain.h。版 1・2 のスクリプトにも同じ表の頭を渡す)。
    registry.Contribute(game_production::kScriptApiPoint, ScriptTerrainPart());
    registry.Contribute(game_production::kScriptApiPoint, ScriptTerrainPartVersion3());
    registry.Contribute(game_production::kScriptApiPoint, ScriptTerrainPartVersion2());
    registry.Contribute(game_production::kScriptApiPoint, ScriptTerrainPartVersion1());
    // スクリプトが変えた地形を、Play を止めたら戻す。
    static const game_production::PlayServiceInfo kEdits{"rm_engine.game_x_terrain.play_edits", &CreatePlayTerrainEdits};
    registry.Contribute(game_production::kPlayServicePoint, kEdits);
}

}  // namespace rm::game_x_terrain

RM_RUNTIME_ENTRY(rm_engine, game_x_terrain, rm::game_x_terrain::RegisterRuntime)
