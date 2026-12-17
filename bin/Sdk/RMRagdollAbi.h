/* RM Engine - スクリプトの API のラグドールの部分 (つなぎ アニメーション × 物理 が提供する)。RmAbi.h と同じ素の C。
 * スクリプトは RMRagdoll.h を include する。これは直接 include しない。この部分は自分のバージョンを持つ:
 * 変えたらそのバージョンを上げる (RM_ABI_VERSION は変えない。物理の表 RmPhysicsApi とも別)。 */
#pragma once

#include <stdint.h>

#define RM_PART_RAGDOLL "rm_engine.animation_x_physics.ragdoll"
#define RM_PART_RAGDOLL_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

/* 部品「ラグドール」の無い物には、どれも 0 を返す。 */
typedef struct RmRagdollApi {
    /* 部品の「ラグドールにする」を入れる (on = 1) / 外す (on = 0。fade: 戻る秒数、負: 部品の欄の秒数)。 */
    int (*enable)(void* ctx, uint64_t entity, int32_t on, float fade);
    /* 1: 体が物理の中にある。 */
    int (*active)(void* ctx, uint64_t entity);
    /* 骨 `bone` (UTF-8。空か null: 全部の体に重さで分ける) の体を力積 (N·s。ワールド) で押す。体がまだ無く「ラグドールにする」が
       入っていれば、体を作ったときに押す。0: その骨の体が無い・入っていない。 */
    int (*addImpulse)(void* ctx, uint64_t entity, const char* bone, float x, float y, float z);
    /* 動きを「姿勢を追う」(strength 0..1) / 「力を抜く」(strength 0) にする (部品の欄を書く)。 */
    int (*setPowered)(void* ctx, uint64_t entity, float strength);
    /* 1: 体がほとんど止まった。0: 動いている・体が無い。 */
    int (*resting)(void* ctx, uint64_t entity);
    /* 1: 腰の前が上を向いている (仰向け)。0: うつ伏せ・体が無い。 */
    int (*faceUp)(void* ctx, uint64_t entity);
    /* 骨の体のワールドの位置 (out: float 3)。0: その骨の体が無い・体が無い。 */
    int (*bonePosition)(void* ctx, uint64_t entity, const char* bone, float* out);
} RmRagdollApi;

#ifdef __cplusplus
}
#endif
