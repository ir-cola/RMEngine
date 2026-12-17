/* RM Engine - スクリプトの API のうち 実績 (プラグイン 実績 が提供する。docs/ACHIEVEMENTS.md)。
 * 素の C で、RmAbi.h と同じ。スクリプトが取り込むのは RMAchievements.h で、これではない。変えたら版を上げる。 */
#pragma once

#include <stdint.h>

#define RM_PART_ACHIEVEMENTS "rm_engine.achievements.achievements"
#define RM_PART_ACHIEVEMENTS_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RmAchievementsApi {
    /* 実績 id を取る。1: 取った (もう取っていても 1)。0: 一覧に無い ID (コンソールに警告 1 回) */
    int (*unlock)(void* ctx, const char* id);
    int (*isUnlocked)(void* ctx, const char* id); /* 1: 取っている */
    /* 進み具合を value に (0〜目標に収める)。目標に届くと取る。戻り: 変えた後の進み具合 (一覧に無い: 0) */
    int (*setProgress)(void* ctx, const char* id, int value);
    int (*addProgress)(void* ctx, const char* id, int delta); /* 進み具合に delta を足す。戻りは setProgress と同じ */
    int (*getProgress)(void* ctx, const char* id); /* 目標のある物: 0〜目標。解除だけの物: 取った 1・まだ 0 */
    int (*goal)(void* ctx, const char* id);        /* 目標 (解除だけの物・一覧に無い: 0) */
    int (*clear)(void* ctx, const char* id);       /* 取り消す (進み具合も 0)。1: 取り消した。0: 記録が無い */
    void (*clearAll)(void* ctx);                   /* 全部取り消す */
} RmAchievementsApi;

#ifdef __cplusplus
}
#endif
