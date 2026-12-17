/* RM Engine - スクリプトの API の道の部分 (プラグイン 道 が提供する)。RmAbi.h と同じ素の C。
 * スクリプトは RMPath.h を include する。これは直接 include しない。この部分は自分のバージョンを持つ:
 * 変えたらそのバージョンを上げる (RM_ABI_VERSION は変えない: 点のイベントは OnEvent に届く)。 */
#pragma once

#include <stdint.h>

#define RM_PART_PATH "rm_engine.path.path"
#define RM_PART_PATH_VERSION 1u
#define RM_PART_PATH_VERSION2 2u /* 版 2: 1 の後ろに、分岐と合流 (RmPathApi2) */

#ifdef __cplusplus
extern "C" {
#endif

/* entity: 部品「道に沿って動く」を持つ物。path: 部品「道」を持つ物。
   道のり (distance) は道の物から見た長さ (道の物の大きさが 1 のとき、ワールドの長さと同じ)。
   progress は道のりを道の長さで割ったもの (0..1)。 */
typedef struct RmPathApi {
    int (*play)(void* ctx, uint64_t entity);                    /* 1: 動き出した。0: 部品が無い・道が使えない (コンソールに 1 回) */
    int (*stop)(void* ctx, uint64_t entity);                    /* 1: 止めた (その場で) */
    int (*playing)(void* ctx, uint64_t entity);                 /* 1: 動いている (点で待っている間も) */
    int (*setSpeed)(void* ctx, uint64_t entity, float speed);   /* 1 秒の道のり。マイナス: 逆に進む */
    float (*speed)(void* ctx, uint64_t entity);
    int (*setDistance)(void* ctx, uint64_t entity, float distance); /* そこへ置く (待つのはやめる) */
    float (*distance)(void* ctx, uint64_t entity);
    int (*setProgress)(void* ctx, uint64_t entity, float progress);
    float (*progress)(void* ctx, uint64_t entity);
    float (*length)(void* ctx, uint64_t path);                  /* 道の長さ。使えない道: 0 */
    int (*pointAt)(void* ctx, uint64_t path, float progress, float out[3]); /* 道の上の所 (ワールド)。1: 答えた */
} RmPathApi;

/* 版 2 (段階 ③ 分岐と合流): 版 1 の表をそのまま先頭に持ち、後ろに足す。
   distance / progress (版 1) は、今走っている道 (currentPath) の値。 */
typedef struct RmPathApi2 {
    RmPathApi v1;
    int (*setRoute)(void* ctx, uint64_t entity, uint64_t path); /* 次の分岐: path がその点の枝なら枝へ、ほか (0) は今の道のまま。1 回で消える */
    uint64_t (*currentPath)(void* ctx, uint64_t entity);         /* 今走っている道の物。0: 部品が無い・道が使えない */
} RmPathApi2;

#ifdef __cplusplus
}
#endif
