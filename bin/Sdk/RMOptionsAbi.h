/* RM Engine - スクリプトの API のうち 遊ぶ人の設定 (options.json。docs/ACCESSIBILITY.md 2-a)。
 * 素の C で、RmAbi.h と同じ。スクリプトが取り込むのは RMOptions.h で、これではない。変えたら版を上げる。 */
#pragma once

#include <stdint.h>

#define RM_PART_OPTIONS "rm_engine.game_production.options"
#define RM_PART_OPTIONS_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

/* 値は JSON の文字 ("50"・"true"・"\"ja\"")。文字を返すものは UTF-8 を buf に (0 終端・cap で切る) 写し、全体の長さを返す
 * (cap が足りなければ大きくして呼び直す。0: 組か欄が無い)。 */
typedef struct RmOptionsApi {
    uint32_t (*get)(void* ctx, const char* group, const char* field, char* buf, uint32_t cap);
    int (*set)(void* ctx, const char* group, const char* field, const char* json); /* 1: その欄がある (値が変われば OptionsChanged) */
    int (*save)(void* ctx);                                                          /* 1: options.json に書けた */
    int (*reset)(void* ctx, const char* group);                                     /* ゲームの既定に戻す ("": 全部)。1: 戻した */
} RmOptionsApi;

#ifdef __cplusplus
}
#endif
