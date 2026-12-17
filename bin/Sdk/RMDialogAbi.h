/* RM Engine - スクリプトの API のうち 会話 (プラグイン 会話 が提供する。docs/LANGUAGE_DIALOG.md)。
 * 素の C で、RmAbi.h と同じ。スクリプトが取り込むのは RMDialog.h で、これではない。変えたら版を上げる。 */
#pragma once

#include <stdint.h>

#define RM_PART_DIALOG "rm_engine.game_dialog.dialog"
#define RM_PART_DIALOG_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RmDialogApi {
    /* 会話のファイル (guid: rm::DialogRef::guid) を始める。partner: 相手 (イベントの e.entity。0: なし)。canvas: 会話の窓
     * (0: シーンの最初の物)。1: 始めた。0: 読めない・会話の窓が無い (コンソールに理由)。 */
    int (*start)(void* ctx, const char* guid, uint64_t partner, uint64_t canvas);
    int (*running)(void* ctx);    /* 1: 会話の途中 */
    void (*stop)(void* ctx);      /* 会話を終える (DialogEnd が届く) */
    void (*next)(void* ctx);      /* 決定を押したのと同じ (文字送りの途中なら全部出す・出し終えていれば次へ) */
    int (*lastChoice)(void* ctx); /* 最後に選んだ選択肢の番号 (0 から。-1: まだ) */
    /* 今出ている選択肢から選ぶ (番号はファイルの中の 0 から。自分で作った選択肢の画面から)。0: 選ぶ所ではない・出ていない選択肢 */
    int (*choose)(void* ctx, int option);
} RmDialogApi;

#ifdef __cplusplus
}
#endif
