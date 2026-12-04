#pragma once
// 地形 - 区画 1 つのメッシュ (docs/TERRAIN.md 5 の ChunkMesh)。細かさの段 (段階 5。Lod.h が選ぶ) ごとに作る。
//
//   段     0..kLodLevels - 1。段 L は点を 2^L マスおきに間引く (段 0 = 全部の 65 x 65 点、段 4 = 16 マスおきの 5 x 5 点)
//   頂点   区画の点 (東と北の隣の区画の端の点も読む: すき間ができない)。位置は区画の角からの m (置く場所は
//          ChunkCorner)。UV = 地形全体の中の場所 (0..1: 層の繰り返しはマテリアルの uvScale で)。法線は段によらず
//          点のまわりの「全部の点」の高さの差から (粗い段でも光の当たり方が細かい段と同じ。区画の境目でも同じ値)
//   三角形 TerrainData.h の分け方 (段のマス (x, z) - (x + 2^L, z + 2^L) の対角線)。表は上 (反時計回り)。穴の点を角に
//          持つ三角形は無い (全部が穴なら三角形 0 個)。穴のある区画は段 0 だけを使う (Lod.h)
//   スカート `skirt` > 0 なら、区画の 4 つの縁から真下へ `skirt` m 垂らした帯 (外向き)。となりの区画と段が違うと
//          縁の線が食い違ってすき間ができるので、それを隠す (深さは Lod.h の ChunkLod::skirt)。穴の点の所には付けない
//   部品   1 つ (材質 0 番: 層のマテリアル)
// メッシュはまわりの区画の点も読む (縁の点・法線) ので、作り直すかどうかはまわり 3 x 3 の区画の版で決める
// (ChunkMeshKey)。純粋 - tests/TestTerrain.cpp・TestTerrainLod.cpp でテストする (点と三角形の数・頂点の高さ・三角形の上の
// 高さが HeightAt と同じ・穴・段・スカート)。

#include "rm_engine/space3d/runtime/Mesh.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

namespace rm::terrain {

// 細かさの段の数 (段 0..4: 1・2・4・8・16 マスおき)。
inline constexpr int kLodLevels = 5;

// 区画 (cx, cz) のメッシュ (区画の角が原点)。`level` は細かさの段 (0..kLodLevels - 1)、`skirt` は縁から垂らす帯の
// 深さ (m。0: 付けない)。
space3d::MeshData ChunkMesh(const TerrainData& t, int cx, int cz, int level = 0, float skirt = 0.f);
// 区画 (cx, cz) の角の場所 (地形の角から。y は 0)。
Vec3 ChunkCorner(const TerrainData& t, int cx, int cz);
// 区画 (cx, cz) のメッシュが読む区画 (まわり 3 x 3) の版を混ぜた印: どれかの版が変わると変わる (描く側はこれが
// 変わった区画だけメッシュを作り直す)。
uint64_t ChunkMeshKey(const TerrainData& t, int cx, int cz);

}  // namespace rm::terrain
