#pragma once
// 地形 × ナビ - 地形 -> ナビの焼く物 (docs/TERRAIN.md 5-7・段階 8)。純粋 (置き場もシーンも読まない) - tests/TestTerrainNav.cpp。
//
//   三角形     マスごとに 2 つ。描く三角形 (ChunkMesh の段 0) と同じ分け方: (x, z) - (x + 1, z + 1) の対角線。角のどれかが穴の
//              三角形は無い (落ちる所)。範囲 (ナビの箱) に触れるマスだけ
//   エリア     マスの一番濃い層 (terrain::DominantLayer: 物理の材質と同じ) の「エリアの名前」が、ナビのエリアの種類 (シーンの
//              設定「ナビ」) の名前と同じなら、その番号。違う・空: ふつう
//   木         「当たり」がオンの木の種類の、範囲に触れる木の幹 (物理と同じ terrain::ScatterChunk の場所・半径・高さ) を 8 角の
//              柱に。歩けない (kAreaNone: 上に立たない)。草・当たりの無い木は入れない

#include "base/Math.h"
#include "rm_engine/game_x_navigation/runtime/Components.h"
#include "rm_engine/game_x_navigation/runtime/NavPorts.h"
#include "rm_engine/navigation/runtime/NavTypes.h"
#include "rm_engine/terrain/runtime/Foliage.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace rm::terrain_x_navigation {

inline constexpr int kTrunkSides = 8;

// 層の場所 (TerrainData::layers の中) ごとのエリアの番号。
std::vector<uint8_t> LayerAreaCodes(const terrain::TerrainData& t, std::span<const game_x_navigation::NavAreaKind> areas);
// 範囲 `bounds` (ワールド) に触れるマスの三角形を `out` に足す。`origin`: 地形の角 (点 0, 0) のワールドの場所。
// `layerAreas`: LayerAreaCodes (足りない場所はふつう)。
void AddGround(const terrain::TerrainData& t, Vec3 origin, const navigation::NavBounds& bounds, std::span<const uint8_t> layerAreas,
               game_x_navigation::NavShape& out);
// 範囲に触れる、当たりのある木の幹の柱 (歩けない) を `out` に足す。`kinds`: 地形の草木の種類の番号と中身。
void AddTrunks(const terrain::TerrainData& t, Vec3 origin, const navigation::NavBounds& bounds,
               std::span<const std::pair<int, terrain::FoliageFile>> kinds, game_x_navigation::NavShape& out);

}  // namespace rm::terrain_x_navigation
