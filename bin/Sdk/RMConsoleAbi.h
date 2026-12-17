/* RM Engine - スクリプトの API のうち デバッグコンソール (プラグイン デバッグコンソール が提供する。docs/DEBUG_CONSOLE.md)。
 * 素の C で、RmAbi.h と同じ。スクリプトが取り込むのは RMConsole.h で、これではない。変えたら版を上げる。
 * 書き出しで「デバッグコンソールを入れる」をオフにしたゲームには、この部品が無い (RMConsole.h の関数は何もしない)。 */
#pragma once

#include <stdint.h>

#define RM_PART_CONSOLE "rm_engine.debug_console.console"
#define RM_PART_CONSOLE_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

/* コマンドの中身: argv はコマンドの名前の後ろの語 (UTF-8)。呼ぶ間だけ有効。 */
typedef void (*RmConsoleRun)(void* user, uint32_t argc, const char* const* argv);
/* user の後片付け: コマンドが消えるとき (外した・足したスクリプトが終わった・ゲームの終わり・足せなかった) に 1 回。 */
typedef void (*RmConsoleRelease)(void* user);

typedef struct RmConsoleApi {
    /* コマンドを足す。name: 英字で始まる英字・数字・. _ - (大文字小文字は同じ)。alias: 日本語の別名 (空: なし)。help: 1 行の説明。
     * 1: 足した。0: 足せない (名前が使えない・もうある。コンソールに理由)。どちらでも user はエンジンが持ち、release で返す。
     * 足したスクリプトが終わる (EndPlay・エンティティと一緒に消える) と、コマンドも消える。 */
    int (*add)(void* ctx, const char* name, const char* alias, const char* help, RmConsoleRun run, void* user, RmConsoleRelease release);
    int (*remove)(void* ctx, const char* name);           /* スクリプトが足したコマンドを外す。1: 外した */
    void (*print)(void* ctx, int level, const char* text); /* コンソールに 1 行 (0 ふつう 1 警告 2 エラー)。ログには書かない */
    int (*run)(void* ctx, const char* line);              /* 打ったのと同じように動かす。1: そのコマンドがあった */
    int (*isOpen)(void* ctx);                             /* 1: 開いている (キーボードはコンソールが使っている) */
} RmConsoleApi;

#ifdef __cplusplus
}
#endif
