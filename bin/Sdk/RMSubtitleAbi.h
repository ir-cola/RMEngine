/* RM Engine - スクリプトの API のうち 字幕 (プラグイン アクセシビリティ が提供する。docs/ACCESSIBILITY.md 2-c)。
 * 素の C で、RmAbi.h と同じ。スクリプトが取り込むのは RMSubtitle.h で、これではない。変えたら版を上げる。 */
#pragma once

#include <stdint.h>

#define RM_PART_SUBTITLE "rm_engine.accessibility.subtitle"
#define RM_PART_SUBTITLE_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RmSubtitleApi {
    /* 字幕の帯に出す (UTF-8)。seconds <= 0: ゲームの設定の「消える秒」。speaker: 話す人 (NULL・"": なし)。
     * 1: 出した。0: 遊ぶ人が字幕をオフにしている・文が空 */
    int (*show)(void* ctx, const char* text, float seconds, const char* speaker);
    void (*clear)(void* ctx); /* 今出ている字幕を全部消す */
} RmSubtitleApi;

#ifdef __cplusplus
}
#endif
