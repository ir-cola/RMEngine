#pragma once
// ゲーム制作 × 地形 - 地形を描く (ゲーム制作 × 3D の口 world_meshes: WorldMeshes.h)。シーンの部品「地形」ごとに、
// 置き場 (TerrainStore.h: エディターは 0.25 秒ごとに中身の印を比べ、変わっていれば読み直す) の地形の区画ごとの
// メッシュ (ChunkMesh) を GPU に上げて覚え、区画ごとの MeshDraw を出す。
// 遠くを粗く (段階 5): 区画ごとに細かさの段 (terrain::ChooseLevel: 画面のずれが部品の「細かさ」px 以下の一番粗い段) を
// 絵ごとに選び、その段のメッシュ (縁にスカート) を描く。段ごとのメッシュは要るときに作り、10 秒使わない段は捨てる。
// GPU のメッシュは区画のまわり 3 x 3 の版 (ChunkMeshKey) で覚え、それが変わった区画だけ作り直す (筆で変わった区画が先)。
// エディターは 1 フレームに 2 ms まで作り、残りはほかの段か前のメッシュのまま描いて次のフレームに (Pending: 描き直しを頼む)。
// 書き出したゲームは要る物をすぐ作る。レンダラーが変わると全部捨てる。10 秒使わない地形は捨てる。
// 塗り分け (段階 4): 区画ごとの MeshDraw に塗り分けの見た目 (space3d::TerrainLook: 層ごとのマテリアルと繰り返しの大きさ・
// 重みの絵) を付ける。重みの絵は地形全体で 1 組 (terrain::PackWeights)。版の変わった区画は、その区画が持つ点の四角だけを
// GPU に書き直す (GpuWeights::Write -> 次の Render の UpdateSubresource の箱)。層の並びが変わったら全部作り直す。

#include "rm_engine/game_x_3d/runtime/WorldMeshes.h"

#include <memory>

namespace rm::game_x_terrain {

std::unique_ptr<game_x_3d::WorldMeshes> CreateTerrainMeshes();

}  // namespace rm::game_x_terrain
