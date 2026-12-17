/* RM Engine - スクリプトの API のナビゲーションの部分 (つなぎ ゲーム制作 × ナビゲーション が提供する)。RmAbi.h と同じ素の C。
 * スクリプトは RMNav.h を include する。これは直接 include しない。この部分は自分のバージョンを持つ:
 * 変えたらそのバージョンを上げる (RM_ABI_VERSION は変えない)。 */
#pragma once

#include <stdint.h>

#define RM_PART_NAV "rm_engine.game_x_navigation.nav"
#define RM_PART_NAV_VERSION 1u
#define RM_PART_NAV_VERSION2 2u /* 版 2: 1 の後ろに、つなぎの線と扉 (RmNavApi2) */
#define RM_PART_NAV_VERSION3 3u /* 版 3: 2 の後ろに、2D とマス目 (RmNavApi3) */
#define RM_PART_NAV_VERSION4 4u /* 版 4: 3 の後ろに、ゲームの中の焼き直し (RmNavApi4) */

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RmNavAgentState {
    int onMesh;       /* ナビメッシュの上にいる */
    int hasPath;      /* 行き先へ向かっている */
    int pending;      /* まだ道を探している */
    int partial;      /* 行き先まで行けない (一番近い所へ) */
    int arrived;      /* 最後の行き先に着いた */
    float remaining;  /* 通路に沿った残りの距離 (m) */
    float velocity[3];
    float desired[3];
} RmNavAgentState;

/* 点はワールドの float 3 つ (2D の物は x, y, 使わない)。エンティティに「ナビの動く者」(か「マス目の動く者」) が無い・ナビメッシュを焼いていない (読む前: 最初の刻みの前) ときは、
   どれも 0 を返す。 */
typedef struct RmNavApi {
    int (*setDestination)(void* ctx, uint64_t entity, const float target[3]);
    int (*stop)(void* ctx, uint64_t entity);
    int (*resume)(void* ctx, uint64_t entity);
    int (*setSpeed)(void* ctx, uint64_t entity, float speed);
    int (*warp)(void* ctx, uint64_t entity, const float position[3]);
    int (*state)(void* ctx, uint64_t entity, RmNavAgentState* out);
    /* 道だけ (動く者なし)。out に点を多くて max 個 (x, y, z ずつ)。返す: 1 着く / 2 一番近い所まで / 0 道が無い */
    int (*findPath)(void* ctx, const float a[3], const float b[3], float* out, int max, int* count);
    int (*raycast)(void* ctx, const float a[3], const float b[3]); /* 1: まっすぐ歩ける */
    int (*closestPoint)(void* ctx, const float p[3], float out[3]);
    int (*randomPoint)(void* ctx, const float center[3], float radius, float out[3]);
    int (*setAreaCost)(void* ctx, const char* name, float cost);
    int (*setAreaOpen)(void* ctx, const char* name, int open);
} RmNavApi;

/* 版 2 (段階 4): 版 1 の表をそのまま先頭に持ち、後ろに足す。 */
typedef struct RmNavApi2 {
    RmNavApi v1;
    int (*completeLink)(void* ctx, uint64_t entity);                     /* 「スクリプトにまかせる」線を渡り終えた */
    int (*setLinkEnabled)(void* ctx, uint64_t linkEntity, int enabled);  /* 部品「つなぎの線」の「使える」 */
    int (*setAreaClosed)(void* ctx, uint64_t areaEntity, int closed);    /* 部品「ナビのエリア」の「閉じている」(扉) */
} RmNavApi2;

/* 版 3 (段階 5): 2D とマス目。版 1 の関数も 2D の物 (Transform 2D) に使える: 点は (x, y, 使わない)。
   下の 2D の関数の点は float 2 つ (x, y)。 */
typedef struct RmNavApi3 {
    RmNavApi2 v2;
    int (*findPath2D)(void* ctx, const float a[2], const float b[2], float* out, int max, int* count); /* 返す値は findPath と同じ */
    int (*raycast2D)(void* ctx, const float a[2], const float b[2]);
    int (*closestPoint2D)(void* ctx, const float p[2], float out[2]);
    int (*randomPoint2D)(void* ctx, const float center[2], float radius, float out[2]);
    /* マス目の道 (マスの真ん中を順に)。directions 4 / 8 / 16。返す: 1 着く / 0 行けない */
    int (*gridFindPath)(void* ctx, const float a[2], const float b[2], int directions, float* out, int max, int* count);
} RmNavApi3;

/* 版 4 (段階 7): ゲームの中の焼き直し。 */
typedef struct RmNavApi4 {
    RmNavApi3 v3;
    int (*rebake)(void* ctx, uint64_t volumeEntity); /* 次の刻みで焼き直す (0: 全部の範囲)。裏で焼いて、終わったら差し替える */
    int (*isRebaking)(void* ctx);
} RmNavApi4;

#ifdef __cplusplus
}
#endif
