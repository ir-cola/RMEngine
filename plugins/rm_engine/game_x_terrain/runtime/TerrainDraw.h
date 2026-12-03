#pragma once
// ゲーム制作 × 地形 - 地形を描く (ゲーム制作 × 3D の口 world_meshes: WorldMeshes.h)。シーンの部品「地形」ごとに、
// 置き場 (TerrainStore.h: エディターは 0.25 秒ごとに中身の印を比べ、変わっていれば読み直す) の地形の区画ごとの
// メッシュ (ChunkMesh) を GPU に上げて覚え、区画ごとの MeshDraw を出す。
// GPU のメッシュは区画のまわり 3 x 3 の版 (ChunkMeshKey) で覚え、それが変わった区画だけ作り直す (筆で変わった区画が先)。
// エディターは 1 フレームに 2 ms まで作り、残りは前のメッシュのまま描いて次のフレームに (Pending: 描き直しを頼む)。
// 書き出したゲームは最初に全部作る。レンダラーが変わると全部捨てる。10 秒使わない地形は捨てる。
// 層は今は 1 つ目のマテリアルだけを地形全体に貼る (繰り返しの大きさは uvScale に。塗り分けは段階 4)。

#include "rm_engine/game_x_3d/runtime/WorldMeshes.h"

#include <memory>

namespace rm::game_x_terrain {

std::unique_ptr<game_x_3d::WorldMeshes> CreateTerrainMeshes();

}  // namespace rm::game_x_terrain
