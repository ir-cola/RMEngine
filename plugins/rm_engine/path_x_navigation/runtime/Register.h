#pragma once
// つなぎ 道 × ナビ (docs/NAVIGATION.md 18-4): ナビの口 source に「動く床」を差し出す
// (plugins/RuntimePlugins.cpp に並べる。書き出したゲームは RM_RUNTIME_ENTRY で呼ぶ)。
//   moves           部品「道に沿って動く」とコライダー (2D) (トリガーでない) を持つ物は動く物 (足場の網に固い物として入れない)
//   platforms       その上の面の真ん中が道に沿って通る所 (道の始めの形のまま、向きは変えない前提)。部品「動く床 (ナビ)」の
//                   「敵が乗れる」を切った床は乗らない
//   platformMoving  Play の間、その床は今動いているか (止まった・速さ 0: 待たずに別の道を探す)

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_x_navigation/runtime/NavPorts.h"

#include <vector>

namespace rm::path_x_navigation {

void RegisterRuntime(RuntimeRegistry& registry);

// 口の中身 (テスト用に出す)。
bool Moves(const game_production::SceneEntity& e);
void CollectPlatforms(const game_production::Scene& scene, const game_x_navigation::Worlds& worlds, std::vector<game_x_navigation::NavPlatform>& out);
bool PlatformMoving(game_production::Scene& scene, int entity);

}  // namespace rm::path_x_navigation
