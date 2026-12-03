#pragma once
// ゲーム制作 × 地形 - 地形を描く (ゲーム制作 × 3D の口 world_meshes: WorldMeshes.h)。シーンの部品「地形」ごとに、
// アセットを読んで解き (TerrainData)、区画ごとのメッシュ (ChunkMesh) を GPU に上げて覚え、区画ごとの MeshDraw を出す。
// GPU のメッシュはアセットの ID・区画・区画の版で覚える (版が変わった区画だけ作り直す。レンダラーが変わると全部捨てる)。
// エディターはアセットの中身を 0.25 秒ごとに見て、変わっていれば読み直す。10 秒使わない地形は捨てる。
// 層は今は 1 つ目のマテリアルだけを地形全体に貼る (繰り返しの大きさは uvScale に。塗り分けは段階 4)。

#include "rm_engine/game_x_3d/runtime/WorldMeshes.h"

#include <memory>

namespace rm::game_x_terrain {

std::unique_ptr<game_x_3d::WorldMeshes> CreateTerrainMeshes();

}  // namespace rm::game_x_terrain
