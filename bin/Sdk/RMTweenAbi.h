/* RM Engine - スクリプトの API の Tween の部分 (プラグイン Tween が提供する)。RmAbi.h と同じ素の C。
 * スクリプトは RMTween.h を include する。これは直接 include しない。この部分は自分のバージョンを持つ:
 * 変えたらそのバージョンを上げる (RM_ABI_VERSION は変えない: 終わりの知らせは OnEvent の "TweenDone")。 */
#pragma once

#include <stdint.h>

#define RM_PART_TWEEN "rm_engine.tween.tween"
#define RM_PART_TWEEN_VERSION 1u

/* つまみ (channel) */
#define RM_TWEEN_POSITION 0
#define RM_TWEEN_ROTATION 1
#define RM_TWEEN_SCALE 2
#define RM_TWEEN_COLOR 3

#ifdef __cplusplus
extern "C" {
#endif

/* 値は float 4 つ: 位置・回転 (度)・大きさは x y z (2D の物: 位置と大きさは x y、回転は z)、色は r g b a。
   mask: 変える成分 (ビット 0..3。透明度だけ: 8)。relative: 1 = 動き始めたときの値に足す。
   ease: 0 一定 1 In 2 Out 3 InOut 4 Bounce 5 Back。loop: 0 1 回 1 繰り返す 2 往復。count: 回数 (0: ずっと)。
   id: 終わったときの OnEvent の "TweenDone" の number。 */
typedef struct RmTweenApi {
    int (*start)(void* ctx, uint64_t entity, int channel, const float value[4], uint32_t mask, int relative, float seconds, int ease,
                 float delay, int loop, int count, double id); /* 1: 始めた。0: 動かせない (コンソールに 1 回知らせる) */
    int (*stop)(void* ctx, uint64_t entity);                   /* その物の全部 (その場で止まる)。止めた数 */
    int (*playing)(void* ctx, uint64_t entity);                /* 1: 何か動いている (待っているものも) */
    int (*play)(void* ctx, uint64_t entity);                   /* その物の部品「動き (Tween)」を始める。始めた数 */
} RmTweenApi;

#ifdef __cplusplus
}
#endif
