// RMTerrain.h - スクリプト用の地形 (プラグイン ゲーム制作 × 地形が提供する)。
//
//   #include "RMTerrain.h"
//   float h;  rm::Vec3 n;
//   if (rm::Terrain::GroundAt(pos, &h, &n)) { ... }   // 地面の高さ (ワールドの Y) と向き。地形の外・穴: false
//   float y = rm::Terrain::HeightAt(pos);               // 地面の高さ (地面が無い所は 0。確かめるときは GroundAt)
//
// 地面は、シーンに置いた地形 (有効な部品「地形」) の三角形 (描く三角形・物理の当たりと同じ)。いくつもの地形が重なる所は
// 一番高い地面。pos は x と z を使う。使い道: 物を地面に置く・NPC を地面に沿わせる。
// 光線で調べるときは物理の rm::Physics::Raycast (RMPhysics.h) がそのまま地形に当たる。
// プラグイン ゲーム制作 × 地形がない (2D のゲーム) と、どれも地面なしを返す。
#pragma once

#include "RM.h"
#include "RMTerrainAbi.h"

namespace rm {

namespace Terrain {
namespace detail {
inline const RmTerrainApi* Api() { return Part<RmTerrainApi>(RM_PART_TERRAIN, RM_PART_TERRAIN_VERSION); }
}  // namespace detail

// `pos` の真下 (と真上) の地面。あれば true と、`height` (ワールドの Y)・`normal` (面の上向き)。どちらも null でよい。
inline bool GroundAt(Vec3 pos, float* height, Vec3* normal = nullptr) {
    const float at[3] = {pos.x, pos.y, pos.z};
    float h = 0, n[3] = {0, 1, 0};
    const RmTerrainApi* a = detail::Api();
    if (!a || !a->groundAt(rm::Api()->ctx, at, &h, n)) return false;
    if (height) *height = h;
    if (normal) *normal = {n[0], n[1], n[2]};
    return true;
}
// 地面の高さ (ワールドの Y)。地面の無い所は 0。
inline float HeightAt(Vec3 pos) {
    float h = 0;
    return GroundAt(pos, &h) ? h : 0.f;
}
}  // namespace Terrain

}  // namespace rm
