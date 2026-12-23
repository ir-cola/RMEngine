#pragma once
// スクリプト API の 2D の部分 (sdk/RM2D.h): Transform 2D。RegisterRuntime が ゲーム制作 の
// kScriptApiPoint に出す。

#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/space2d/runtime/Transform2D.h"

namespace rm::game_x_2d {

const game_production::ScriptApiPart& ScriptTransform2DPart();
const game_production::ScriptApiPart& ScriptTransform2DPart2();  // (とワールド: RmTransform2DApi2)
// Entity::SetParent(p, keepWorld): `newParent` の下でも今の場所に残るように Transform 2D を変える。
void KeepWorld2D(game_production::Scene& scene, int entity, int newParent);
// エンティティが画面のどこにいるか (親の Transform 2D も含める。z = 0、画面の奥向き):
// 2D の空間の ゲーム制作 の PlaceInfo (2D のゲームの音はそこから聞こえる)。
bool Pose2D(const game_production::Scene& scene, int entity, game_production::Pose& out);
// ゴースト (game_production の Ghost.h): 世界での位置・回転・大きさを読む / その値に置く (PlaceInfo)。
bool GhostRead2D(const game_production::Scene& scene, int entity, game_production::GhostPose& out);
bool GhostWrite2D(game_production::Scene& scene, int entity, const game_production::GhostPose& pose);
// ヒットストップの震え (game_production の LocalTime.h): Transform 2D の位置 (親から見た。x, y) を読む / 書く (PlaceInfo)。
bool LocalPosition2D(const game_production::Scene& scene, int entity, Vec3& out);
bool SetLocalPosition2D(game_production::Scene& scene, int entity, Vec3 position);
// エンティティのワールド行列 (親の Transform 2D をたどる)。
space2d::Mat3 WorldMatrix2D(game_production::Scene& scene, int entity);

}  // namespace rm::game_x_2d
