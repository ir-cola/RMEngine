/* RM Engine - スクリプトの API のうち エフェクト (ゲーム制作 × エフェクト が提供する。docs/EFFECTS.md 2-6)。
 * 素の C で、RmAbi.h と同じ。スクリプトが取り込むのは RMEffects.h で、これではない。変えたら版を上げる
 * (RM_ABI_VERSION は変えない: 終わりの知らせは OnEvent の "EffectDone")。 */
#pragma once

#include <stdint.h>

#define RM_PART_EFFECTS "rm_engine.game_x_effects.effects"
#define RM_PART_EFFECTS_VERSION 1u

/* 頼み (command) */
#define RM_EFFECTS_PLAY 0
#define RM_EFFECTS_STOP 1

/* 尋ねる (query) */
#define RM_EFFECTS_PLAYING 0
#define RM_EFFECTS_TIME 1

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RmEffectsApi {
    /* entity: 部品「エフェクト」を持つ物。1: 頼んだ。0: 部品が無い (コンソールに 1 回知らせる)。当たるのはこのフレームのシステムの番 (Tick の後)。 */
    int (*command)(void* ctx, uint64_t entity, int command);
    /* 出しているか (1 / 0)・時刻 (秒)。部品が無い: 0。 */
    float (*query)(void* ctx, uint64_t entity, int what);
    /* その場に出す (guid: rm::EffectRef::guid)。位置 (px, py, pz) と、エフェクトの上を向ける向き (ux, uy, uz。0 0 0: そのまま)。
     * parent != 0: その物の子に (位置と向きはその物から見て: 付いていく)。作った物の id (出せない: 0)。終わったら物ごと消える。 */
    uint64_t (*spawn)(void* ctx, const char* guid, float px, float py, float pz, float ux, float uy, float uz, uint64_t parent);
} RmEffectsApi;

#ifdef __cplusplus
}
#endif
