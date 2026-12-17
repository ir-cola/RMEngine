/* RM Engine - スクリプトの API のうち ゲームの AI (プラグイン ゲームの AI が提供する。docs/GAME_AI.md)。
 * 素の C で、RmAbi.h と同じ。スクリプトが取り込むのは RMAI.h で、これではない。変えたら版を上げる (後ろに足す)。 */
#pragma once

#include <stdint.h>

#define RM_PART_AI "rm_engine.game_ai.ai"
#define RM_PART_AI_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

/* 点はワールドの float 3 つ (2D の物は x, y, 使わない)。部品「目と耳」の無い物・Play の最初の刻みの前は 0 を返す。 */
typedef struct RmAiApi {
    /* 音を出す (次の刻みに、聞こえる距離 × loudness の中の AI が聞く)。maker: 鳴らした物 (0: 無し)。気づくタグの物なら相手にされる */
    void (*makeNoise)(void* ctx, const float at[3], float loudness, uint64_t maker);
    int (*canSee)(void* ctx, uint64_t entity);        /* 1: 相手が今見えている */
    int (*isAware)(void* ctx, uint64_t entity);       /* 1: 気づいている (見えている・覚えている間) */
    uint64_t (*target)(void* ctx, uint64_t entity);   /* 気づいた相手 (0: いない) */
    int (*lastKnown)(void* ctx, uint64_t entity, float out[3]); /* 相手の分かっている所 (見えている: 今 / 見失った: 最後に見た所)。0: 気づいていない */
    /* 黒板の値 (決まった名前 (見えている・距離 …) と自分の値)。1: ある。0: 無い名前 (*out はそのまま) */
    int (*value)(void* ctx, uint64_t entity, const char* name, float* out);
    int (*setValue)(void* ctx, uint64_t entity, const char* name, float value); /* 自分の値を書く (無ければ足す)。0: 決まった名前・AI でない */
} RmAiApi;

#ifdef __cplusplus
}
#endif
