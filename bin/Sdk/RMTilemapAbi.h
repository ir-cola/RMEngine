/* RM Engine - スクリプト API のタイルマップの部分 (ゲーム制作 × タイルマップが提供する)。RmAbi.h と同じ素の C。
 * スクリプトはこれでなく RMTilemap.h を include する。部分ごとに版があり、部分を変えたら版を上げる。
 *
 * layer: タイルの層のエンティティ。cell: {x, y} (マス。Y が上)。value: マスの値 (列 | 行 << 8 | 絵の元 << 16 |
 * 反転のビット 24〜26。0 = 空)。層でないエンティティでは、どれも何もせず 0 を返す。
 * 文字を返すものは、`out` に入るだけ書いて (末尾の 0 付き) 文字の長さを返す。 */
#pragma once

#include <stdint.h>

#define RM_PART_TILEMAP "rm_engine.game_x_tilemap.tilemap"
#define RM_PART_TILEMAP_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RmTilemapApi {
    int (*has)(void* ctx, uint64_t layer);
    int (*cellAt)(void* ctx, uint64_t layer, const float world[2], int32_t out[2]);      /* ワールドの点 -> マス */
    int (*cellCenter)(void* ctx, uint64_t layer, const int32_t cell[2], float out[2]); /* マスの真ん中 (ワールド) */
    uint32_t (*get)(void* ctx, uint64_t layer, const int32_t cell[2]);
    int (*set)(void* ctx, uint64_t layer, const int32_t cell[2], uint32_t value);      /* 値が変わったら 1 */
    int (*fill)(void* ctx, uint64_t layer, const int32_t min[2], const int32_t max[2], uint32_t value);
    uint32_t (*tileNamed)(void* ctx, uint64_t layer, const char* name);
    int (*name)(void* ctx, uint64_t layer, uint32_t value, char* out, int size);
    int (*hasTag)(void* ctx, uint64_t layer, uint32_t value, const char* tag);
    int (*data)(void* ctx, uint64_t layer, uint32_t value, const char* field, char* out, int size);
    /* オートタイルの種類の名前で塗る (まわりも選び直す)。kind が "": 消して、まわりを選び直す。 */
    int (*paint)(void* ctx, uint64_t layer, const int32_t cell[2], const char* kind);
    int (*kind)(void* ctx, uint64_t layer, uint32_t value, char* out, int size); /* オートタイルの種類の名前 */
} RmTilemapApi;

#ifdef __cplusplus
}
#endif
