#pragma once
// 地形 - 区画 1 つのメッシュ (docs/TERRAIN.md 5 の ChunkMesh)。今は細かさ 1 段だけ (全部の点。遠くを粗くするのは段階 5)。
//
//   頂点   区画の 65 x 65 点 (東と北の隣の区画の端の点も読む: すき間ができない)。位置は区画の角からの m
//          (置く場所は ChunkCorner)。UV = 地形全体の中の場所 (0..1: 層の繰り返しはマテリアルの uvScale で)。
//          法線は点のまわりの高さの差から (区画の境目でも同じ値になるので、つなぎ目が見えない)
//   三角形 TerrainData.h の分け方 (マス (x, z) - (x + 1, z + 1) の対角線)。表は上 (反時計回り)。穴の点を角に持つ
//          三角形は無い (全部が穴なら三角形 0 個)
//   部品   1 つ (材質 0 番: 層のマテリアル)
// メッシュはまわりの区画の点も読む (縁の点・法線) ので、作り直すかどうかはまわり 3 x 3 の区画の版で決める
// (ChunkMeshKey)。純粋 - tests/TestTerrain.cpp でテストする (点と三角形の数・頂点の高さ・三角形の上の高さが
// HeightAt と同じ・穴)。

#include "rm_engine/space3d/runtime/Mesh.h"
#include "rm_engine/terrain/runtime/TerrainData.h"

namespace rm::terrain {

// 区画 (cx, cz) のメッシュ (区画の角が原点)。
space3d::MeshData ChunkMesh(const TerrainData& t, int cx, int cz);
// 区画 (cx, cz) の角の場所 (地形の角から。y は 0)。
Vec3 ChunkCorner(const TerrainData& t, int cx, int cz);
// 区画 (cx, cz) のメッシュが読む区画 (まわり 3 x 3) の版を混ぜた印: どれかの版が変わると変わる (描く側はこれが
// 変わった区画だけメッシュを作り直す)。
uint64_t ChunkMeshKey(const TerrainData& t, int cx, int cz);

}  // namespace rm::terrain
