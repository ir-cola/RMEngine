#pragma once
// コネクター 音 × 物理 (docs/AUDIO_MIXER.md 8 章。plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で
// 呼ぶ): 音源の「壁でこもる」が尋ねる壁 (ゲーム制作 × 音 の口 rm_engine.game_x_audio.sound_ray) に、物理の光線
// (PhysicsWorld::Raycast) とコライダーの「音を通す強さ」で答える。

#include "base/Math.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"

namespace rm::audio_x_physics {

void RegisterRuntime(RuntimeRegistry& registry);

// `from` から `to` を音が通る割合 (SoundRayInfo::pass): 線分に当たるコライダーの「音を通す強さ」を順に掛ける (多くて
// kMaxWalls 枚。トリガーは見ない)。`ignore` (音源) には当たらない。聞く人 `listener` (ゲームのカメラ) とその親たち
// (一人称のカメラを子に持つプレイヤーの体) は通り抜ける。コライダーの部品が無い物 (タイルマップの当たり): 0。
// 物理のワールドがまだ無い: 1。
inline constexpr int kMaxWalls = 8;
float PassAlong(game_production::Scene& scene, Vec3 from, Vec3 to, int ignore, int listener = 0);
// `entity` が `listener` 自身かその親 (をたどった先) か。
bool HoldsListener(const game_production::Scene& scene, int entity, int listener);
// エンティティ `entity` の「音を通す強さ」(コライダー / コライダー (2D)。無い: 0)。
float SoundPassOf(const game_production::Scene& scene, int entity);

}  // namespace rm::audio_x_physics
