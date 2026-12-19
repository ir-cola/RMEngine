/* RM Engine - スクリプトの API のうち タイムライン (プラグイン タイムライン が提供する。docs/TIMELINE.md)。
 * 素の C で、RmAbi.h と同じ。スクリプトが取り込むのは RMTimeline.h で、これではない。変えたら版を上げる
 * (RM_ABI_VERSION は変えない: 終わりの知らせは OnEvent の "TimelineDone")。 */
#pragma once

#include <stdint.h>

#define RM_PART_TIMELINE "rm_engine.timeline.timeline"
#define RM_PART_TIMELINE_VERSION 1u

/* 頼み (command) */
#define RM_TIMELINE_PLAY 0
#define RM_TIMELINE_PAUSE 1
#define RM_TIMELINE_STOP 2
#define RM_TIMELINE_SEEK 3
#define RM_TIMELINE_SKIP 4

/* 尋ねる (query) */
#define RM_TIMELINE_TIME 0
#define RM_TIMELINE_LENGTH 1
#define RM_TIMELINE_PLAYING 2

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RmTimelineApi {
    /* entity: 部品「タイムラインを流す」を持つ物。guid: PLAY で差し替えるタイムライン (rm::TimelineRef::guid。null / "": そのまま)。
     * seconds: SEEK の時刻。1: 頼んだ。0: 部品が無い (コンソールに 1 回知らせる)。当たるのはこのフレームのシステムの番 (Tick の後)。 */
    int (*command)(void* ctx, uint64_t entity, int command, const char* guid, float seconds);
    /* 時刻 (秒)・長さ (秒。読んだ後。まだ: 0)・流れているか (1 / 0)。部品が無い: 0。 */
    float (*query)(void* ctx, uint64_t entity, int what);
} RmTimelineApi;

#ifdef __cplusplus
}
#endif
