#pragma once
// 地形 × 物理 - 地形の区画 -> 物理の高さの格子 (docs/TERRAIN.md 5-5)。
//
//   区画 1 つ  = 物理の動かない物体 1 つ (StaticGeometry に高さの格子 1 つ)。64 マス = 65 x 65 点 (東と北の隣の区画の端の
//                点も読む: 区画の境目にすき間ができない)。点 (0, 0) = 区画の角 (持ち主 = 地形のエンティティの中。物理は
//                持ち主の場所だけを使う: StaticOwner::positionOnly)。マスの大きさ = 地形のマス
//   三角形     地形の分け方 (TerrainData.h: (x, z) - (x + 1, z + 1) の対角線) と Jolt の HeightFieldShape は同じ。穴の点は
//              Jolt の「当たり無し」(角のどれかが穴の三角形は無い: 描く三角形と同じ決まり)
//   ずれ       Jolt が高さを縮めるときのずれは 1 cm まで (kMaxError)
//   材質       マスの材質の番号 = そのマスの一番濃い層の場所 (terrain::DominantLayer。0..7)。光線の RayHit::material で
//              当たった所の層が分かる (足音)。塗っていない区画も全部 0 で持つ (材質の無い格子の光線は -1 になるため)
//   版         区画とその東・北・北東の区画の版と、層の並びを混ぜた物 (ChunkGridVersion)。変わった区画だけ物理が作り直す
//   木 (段階 6) 区画ごとにもう 1 つの物体: 「当たり」がオンの木の種類 (.rmfoliage) の、その区画の木 (濃さで生やした物も
//              1 本ずつ置いた物も。描くのと同じ terrain::ScatterChunk) の幹のカプセル。根元から高さ (幹の高さ x 大きさ)・
//              半径 (幹の半径 x 大きさ)。区画のまわり 3 x 3 の版と種類の中身が変わったら作り直す
//   少しずつ   (段階 10 の残り) 形の中身は物理が要るときに作る (StaticPiece::make: 地形の変えない写しを持つ)。動く物 (剛体の
//              「動く」「キネマティック」・キャラクター) とカメラから kUrgentMeters の中の区画は急ぐ (その刻みで作る)。ほかは
//              急がない (StaticPiece::later: 物理が裏のスレッドで、初めの注目点に近い順に作る)。大きな地形で Play の始めに全部の
//              区画の形を作って止まらない (8 km 四方: 1.4 秒 -> 数 ms)
// 純粋 (Jolt を知らない) - tests/TestTerrainPhysics.cpp。

#include "rm_engine/physics/runtime/StaticShapes.h"
#include "rm_engine/terrain/runtime/Foliage.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

#include <cstdint>
#include <memory>
#include <span>
#include <utility>

namespace rm::terrain_x_physics {

inline constexpr float kMaxError = 0.01f;  // Jolt が高さを縮めたときのずれの上限 (m)
inline constexpr float kUrgentMeters = 32.f;  // 動く物・カメラからこの距離 (横) の中の区画は、その刻みで作る
inline constexpr size_t kNowChunks = 64;  // 区画がこの数までの地形 (既定の 512 m) は全部をその刻みで作る (今までどおり)
inline constexpr double kKindsSeconds = 1.0;  // 当たりのある木の種類のファイルを読み直す間隔 (秒)

// 区画 (cx, cz) の形 (全部が穴: 空の形 - 物理は物体を作らない)。
physics::StaticGeometry ChunkGeometry(const terrain::TerrainData& t, int cx, int cz);
// その形が読む区画 (自分・東・北・北東) の版を混ぜた印 (0 にはならない)。
uint64_t ChunkGridVersion(const terrain::TerrainData& t, int cx, int cz);
// 物理の口の鍵 (区画の番号)。
uint64_t ChunkKey(int cx, int cz);
// 区画 (cx, cz) の木の幹のカプセル。`kinds`: 地形の草木の種類の番号と中身 (当たりの無い種類・草は飛ばす)。
physics::StaticGeometry ChunkTrees(const terrain::TerrainData& t, int cx, int cz, std::span<const std::pair<int, terrain::FoliageFile>> kinds);
// 木の物体の鍵 (区画の高さの格子の鍵と重ならない)。
uint64_t TreesKey(int cx, int cz);

// 物理のワールド (Play のコピー) ごとに 1 つ: シーンの地形の区画の形 (版の変わった区画だけ作り直して覚えておく)。
std::unique_ptr<physics::StaticShapeSource> CreateTerrainShapes();

}  // namespace rm::terrain_x_physics
