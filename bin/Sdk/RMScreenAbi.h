/* RM Engine - スクリプトの API のうち 画面のフラッシュ (docs/ACCESSIBILITY.md 2-b)。
 * 素の C で、RmAbi.h と同じ。スクリプトが取り込むのは RMScreen.h で、これではない。変えたら版を上げる。 */
#pragma once

#include <stdint.h>

#define RM_PART_SCREEN "rm_engine.game_production.screen"
#define RM_PART_SCREEN_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RmScreenApi {
    /* 画面全体に色を重ね、seconds 秒で消す (前のフラッシュは置き換える。seconds <= 0: 止める)。strength 0..1。
     * 遊ぶ人の「点滅・フラッシュを弱める」が掛かる。 */
    void (*flash)(void* ctx, float r, float g, float b, float a, float strength, float seconds);
} RmScreenApi;

#ifdef __cplusplus
}
#endif
