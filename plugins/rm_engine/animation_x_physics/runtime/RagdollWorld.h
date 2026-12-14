#pragma once
// アニメーション × 物理 - Play の間のラグドール (docs/RAGDOLL.md 5 章)。部品「ラグドール」(Ragdoll.h) ごとに、
// 「ラグドールにする」の間は Jolt の Ragdoll (骨ごとのカプセルと SwingTwist の関節) を物理のワールドに入れ、その体の位置を
// 同じ物のアニメーターの「外から置く姿勢」(game_x_animation::AnimatorRun::drive) に書く。体はシーンの PlayState が持ち、
// 物理のワールドが消える前 (JoltAccess::OnClose) か、部品・物が無くなったときに片付ける。
//
//   システム「ラグドール」       Frame 95 (アニメーション 100 の前): 入れる / 出す (フェード)・体 → 骨・全身なら物の位置を腰へ
//   システム「ラグドール (前)」  Fixed -2 (物理 0 の前): 「姿勢を追う」のモーターの目標・「この骨から下だけ」の上の端を
//                                 アニメーションの骨へ

#include "base/Math.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"

#include <cstddef>
#include <optional>
#include <string_view>

namespace rm::animation_x_physics {

void RunRagdolls(game_production::SystemContext& ctx);
void RunRagdollsFixed(game_production::SystemContext& ctx);

// --- スクリプト (RMRagdoll.h) とテスト ---
// 体が物理の中にあるか。
bool RagdollActive(game_production::Scene& scene, int entity);
// 部品の「ラグドールにする」を入れる / 外す。`fade` (外すとき): 戻る秒数 (負: 部品の欄の秒数)。false: 部品が無い。
bool EnableRagdoll(game_production::Scene& scene, int entity, bool on, float fade = -1);
// 骨 `bone` の体を力積 `impulse` (N·s。ワールド) で押す。空: 全部の体に重さで分ける。体がまだ無く「ラグドールにする」が
// 入っていれば、体を作ったときに押す。false: 部品が無い・その骨の体が無い・入っていない。
bool AddRagdollImpulse(game_production::Scene& scene, int entity, std::string_view bone, Vec3 impulse);
// 体がほとんど止まった (速さ 0.2 m/s・回る速さ 0.6 rad/s より遅いか、眠っている)。nullopt: 体が無い。
std::optional<bool> RagdollResting(game_production::Scene& scene, int entity);
// 根の体 (腰) の前 (モデルの +Z) が上を向いているか (仰向け)。nullopt: 体が無い。
std::optional<bool> RagdollFaceUp(game_production::Scene& scene, int entity);
// 物理の中の体の数 (無い: 0) と、骨の体のワールドの位置 (無い: nullopt)。
size_t RagdollBodies(game_production::Scene& scene, int entity);
std::optional<Vec3> RagdollBonePosition(game_production::Scene& scene, int entity, std::string_view bone);

}  // namespace rm::animation_x_physics
