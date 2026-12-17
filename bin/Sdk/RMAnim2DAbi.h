/* RM Engine - スクリプト API の 2D アニメーション部分 (ゲーム制作 × 2D アニメーション が提供する)。RmAbi.h と同じ
 * 素の C。スクリプトが include するのは RMAnim2D.h で、これではない。変えたらバージョンを上げる。 */
#pragma once

#include <stdint.h>

#define RM_PART_SPRITE_ANIMATOR "rm_engine.game_x_animation2d.sprite_animator"
#define RM_PART_SPRITE_ANIMATOR_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

/* エンティティのスプライトのアニメーター。持たないエンティティに対しては何もしない (0 を返す)。文字はすべて UTF-8。
   文字を返す関数は長さを返す (cap を超えたら書かない分もある)。 */
typedef struct RmSpriteAnimatorApi {
    int (*has)(void* ctx, uint64_t entity);
    int (*playClip)(void* ctx, uint64_t entity, const char* clip); /* 無いクリップ: 0 */
    int (*hasClip)(void* ctx, uint64_t entity, const char* clip);
    uint32_t (*clip)(void* ctx, uint64_t entity, char* buf, uint32_t cap);
    void (*setPaused)(void* ctx, uint64_t entity, int paused);
    int (*paused)(void* ctx, uint64_t entity);
    float (*speed)(void* ctx, uint64_t entity);
    void (*setSpeed)(void* ctx, uint64_t entity, float speed);
    int (*loop)(void* ctx, uint64_t entity);
    void (*setLoop)(void* ctx, uint64_t entity, int loop);
    float (*time)(void* ctx, uint64_t entity); /* 秒 */
    void (*setTime)(void* ctx, uint64_t entity, float seconds);
    float (*duration)(void* ctx, uint64_t entity);
    int (*ended)(void* ctx, uint64_t entity);
    int (*frame)(void* ctx, uint64_t entity); /* 今のコマ (セルの番号。無ければ -1) */
    /* 状態とルール */
    int (*setParam)(void* ctx, uint64_t entity, const char* name, float value, int trigger);
    float (*param)(void* ctx, uint64_t entity, const char* name);
    uint32_t (*state)(void* ctx, uint64_t entity, char* buf, uint32_t cap);
    float (*stateTime)(void* ctx, uint64_t entity); /* 0..1 */
    int (*playState)(void* ctx, uint64_t entity, const char* state);
} RmSpriteAnimatorApi;

#ifdef __cplusplus
}
#endif
