#pragma once
// タイルマップ × ナビ のランタイム部分 (ゲーム制作 × ナビゲーションの口。docs/TILEMAP.md 11-1・NAVIGATION.md 16):
//   source  当たりを作る層の、当たりの形のあるタイルとタグ「通れない」のタイルを、ナビメッシュ 2D の壁に
//   grid    マス目の動く者・マス目の道へ: どれかの層にタイルのあるマスが歩ける。当たりを作る層の当たり / タグ
//           「通れない」のマスは通れない。費用はタイルの独自データ「移動コスト」(無ければ 1。層が重なれば大きい方)
// plugins/RuntimePlugins.cpp に並べる。

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_x_navigation/runtime/NavPorts.h"

#include <vector>

namespace rm::tilemap_x_navigation {

inline constexpr char kBlockedTag[] = "通れない";
inline constexpr char kCostField[] = "移動コスト";
// タグ「はしご」: 横から見るナビの横の動く者が登り降りする (縦に続くマスで 1 本。docs/NAVIGATION.md 18-2)。
inline constexpr char kLadderTag[] = "はしご";

void RegisterRuntime(RuntimeRegistry& registry);

// 口の中身 (テスト用に出す)。
void CollectTileWalls(const game_x_navigation::NavSourceContext& ctx, std::vector<game_x_navigation::NavShape>& out);
void CollectGrids(const game_production::Scene& scene, const game_x_navigation::Worlds& worlds, const game_production::AssetAccess* assets,
                  std::vector<game_x_navigation::NavGridData>& out);

}  // namespace rm::tilemap_x_navigation
