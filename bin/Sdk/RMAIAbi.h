/* RM Engine - スクリプトの API のうち ゲームの AI (プラグイン ゲームの AI が提供する。docs/GAME_AI.md)。
 * 素の C で、RmAbi.h と同じ。スクリプトが取り込むのは RMAI.h で、これではない。変えたら版を上げる (後ろに足す)。 */
#pragma once

#include <stdint.h>

#define RM_PART_AI "rm_engine.game_ai.ai"
#define RM_PART_AI_VERSION 1u
#define RM_PART_AI_VERSION2 2u /* 版 2: 1 の後ろに、状態 (RmAiApi2) */
#define RM_PART_AI_VERSION3 3u /* 版 3: 2 の後ろに、群れ (RmAiApi3) */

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

/* 版 2 (段階 A2): 版 1 の表をそのまま先頭に持ち、後ろに足す。状態は部品「AI」のルール (.rmai) のもの。 */
typedef struct RmAiApi2 {
    RmAiApi v1;
    /* 今の状態の名前 (UTF-8) を out に (cap バイトまで。終わりの 0 を含む)。返す: 名前のバイト数 (0: 状態が無い・AI でない) */
    int (*state)(void* ctx, uint64_t entity, char* out, int cap);
    /* ルールを待たずにその状態へ (次の刻みに移り、OnEvent("AIState") が届く)。0: 無い状態・ルールの無い AI */
    int (*setState)(void* ctx, uint64_t entity, const char* name);
} RmAiApi2;

/* 版 3 (段階 A3): 版 2 の表をそのまま先頭に持ち、後ろに足す。 */
typedef struct RmAiApi3 {
    RmAiApi2 v2;
    /* 仲間に知らせる: self の部品「目と耳」の「知らせる距離」の中の、同じチームの AI へ (次の刻みに届く。受けた AI は「知らされた」)。
       target: 相手 (0: 分からない)・at: その所。0: self が目と耳の AI でない (Play の最初の刻みの前も) */
    int (*alert)(void* ctx, uint64_t self, uint64_t target, const float at[3]);
} RmAiApi3;

#ifdef __cplusplus
}
#endif
