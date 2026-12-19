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
// 地形の絵) を付ける。地形の絵 (高さ・穴・重み: terrain の TerrainMaps.h) は地形全体の粗い絵と、目のまわりの区画の絵
// (区画の絵の配列の 1 枚ずつ。要らなくなった物を使い回す)。版の変わった区画は、粗い絵のその区画の点の四角と、その区画を読む
// 区画の絵だけを GPU に書き直す (GpuTerrainMaps::WriteCoarse / WritePage -> 次の Render の UpdateSubresource)。層の並びが
// 変わったら全部作り直す。
// 草木 (段階 6): 地形の草木の種類 (.rmfoliage) ごと・区画ごとに、生やす場所 (terrain::ScatterChunk) を作って覚える (区画の
// まわり 3 x 3 の版・種類の中身・草の濃さが変わったら作り直す。エディターは区画のメッシュと同じ 2 ms の中で)。カメラから区画の
// 箱までが部品の「木 / 草を描く距離」より近い区画だけ。遠い区画は先頭から一部だけ (terrain::FarCount)。
//   木   1 本ずつ MeshDraw (同じモデルの木はレンダラーが 1 回のインスタンス描画にまとめる。影を落とす・天候の形にも入る)
//   草   区画ごとに置き場所を GPU に 1 回だけ置き (space3d::GpuPlaces)、草の束 (BundleDraw) で描く (影なし)
// 形はモデル (WorldMeshesFrame::model) か、板のマテリアルを 2 枚十字に組んだ板 (幅・高さごとに 1 つ GPU に上げる。材質が不透明
// なら切り抜きにする)。モデルがまだ読めていない間は描かない (エディター: 10 秒まで描き直しを頼む)。

#include "rm_engine/game_x_3d/runtime/WorldMeshes.h"
#include "rm_engine/terrain/runtime/Foliage.h"

#include <memory>

namespace rm::game_x_terrain {

std::unique_ptr<game_x_3d::WorldMeshes> CreateTerrainMeshes();

// 地形の草の葉を遠くで減らす量 (docs/FIX_LIST.md 5-f)。部品の「遠くの草の葉を減らす」`fewerFar` がオフ: 減らさない (遊ぶ人の
// 設定によらない: 作る人がこの地形の見た目を決めた)。オン: 遊ぶ人の画質の「草の量」`grass` (WorldMeshesFrame::grass) で、
// 高: 減らさない・中: Some・低: More。
terrain::GrassBladeCut GrassCutOf(bool fewerFar, game_x_3d::GraphicsQuality grass);

}  // namespace rm::game_x_terrain
