/* RM Engine - スクリプトの API のうち ゲームの言語と文字の表 (プラグイン ゲーム UI が提供する。docs/LANGUAGE_DIALOG.md)。
 * 素の C で、RmAbi.h と同じ。スクリプトが取り込むのは RMLang.h で、これではない。変えたら版を上げる。 */
#pragma once

#include <stdint.h>

#define RM_PART_LANG "rm_engine.game_ui.lang"
#define RM_PART_LANG_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

/* 文字を返すものは、UTF-8 を buf に (0 終端・cap で切る) 写し、全体の長さをバイトで返す (cap が足りなければ大きくして呼び直す)。 */
typedef struct RmLangApi {
    uint32_t (*current)(void* ctx, char* buf, uint32_t cap);          /* 今の言語 ("ja") */
    int (*set)(void* ctx, const char* language);                       /* 1: 変えた。0: 一覧に無い言語 */
    uint32_t (*count)(void* ctx);                                      /* ゲームの設定の「言語の一覧」の数 */
    uint32_t (*at)(void* ctx, uint32_t index, char* buf, uint32_t cap); /* その一覧の index 番目 */
    /* 今の言語の `key` の文の {0} {1} … に args を入れた物 (n 個)。キーが無い: キーそのもの (1 回だけ警告)。 */
    uint32_t (*format)(void* ctx, const char* key, const char* const* args, uint32_t n, char* buf, uint32_t cap);
    int (*has)(void* ctx, const char* key);                            /* 1: 表にそのキーがある */
    /* その文字 (UI) を文字の表のキーで出す ("": キーを外して「文字」を出す)。0: 文字 (UI) が無い。 */
    int (*setKey)(void* ctx, uint64_t entity, const char* key);
} RmLangApi;

#ifdef __cplusplus
}
#endif
