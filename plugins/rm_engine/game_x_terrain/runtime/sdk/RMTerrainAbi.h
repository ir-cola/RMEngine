/* RM Engine - スクリプト API の地形の部分 (ゲーム制作 × 地形が提供する)。RmAbi.h と同じ素の C。
 * スクリプトはこれでなく RMTerrain.h を include する。部分ごとに版があり、部分を変えたら版を上げる。
 *
 * at: ワールドの点 {x, y, z} (x と z を使う)。地面 = シーンに置いた地形 (有効な部品「地形」) の三角形 (描く三角形と同じ)。
 * いくつもの地形が重なる所は一番高い地面。地形の外・穴は地面なし (0 を返し、何も書かない)。 */
#pragma once

#include <stdint.h>

#define RM_PART_TERRAIN "rm_engine.game_x_terrain.terrain"
#define RM_PART_TERRAIN_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RmTerrainApi {
    /* 地面があれば 1 と、height (ワールドの Y)・normal (面の上向き、長さ 1)。どちらも NULL でよい。 */
    int (*groundAt)(void* ctx, const float at[3], float* height, float normal[3]);
} RmTerrainApi;

#ifdef __cplusplus
}
#endif
