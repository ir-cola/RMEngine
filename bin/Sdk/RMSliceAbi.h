/* RM Engine - スクリプトの API の「斬る」の部分 (プラグイン ゲーム制作 × 形の加工 が提供する)。RmAbi.h と同じ素の C。
 * スクリプトは RMSlice.h を include する。これは直接 include しない。この部分は自分のバージョンを持つ:
 * 変えたらそのバージョンを上げる (RM_ABI_VERSION は変えない)。 */
#pragma once

#include <stdint.h>

#define RM_PART_SLICE "rm_engine.game_x_mesh_edit.slice"
#define RM_PART_SLICE_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

/* 刃 (ワールド)。面の上の線を伸ばした面で斬る。線は origin を通って across の向きに進み、normal が表 (かけらの「表」の側)。
   伸ばす向きは across × normal。 */
typedef struct RmSliceBlade {
    float origin[3];
    float across[3];
    float normal[3];
    int32_t shape;    /* 0: まっすぐ・1: くの字・2: 波・3: 弧 */
    float length;     /* 線の長さ (m。くの字・波・弧を作る幅。外はまっすぐ伸ばす) */
    float bendAngle;  /* くの字: 曲がる角度 (度。+ で表の側へ) */
    float bendAt;     /* くの字: 曲がる場所 (線の始めから 0..1) */
    float height;     /* 波: 山から谷まで・弧: 膨らみ (m) */
    int32_t waves;    /* 波の数 */
    int32_t segments; /* 波 1 つ・弧を分ける数 */
    float width;      /* 斬る範囲: 線の向きの幅 (m。origin を真ん中に)。0: どこまでも */
    float depth;      /* 斬る範囲: 伸ばす向きの幅 (m)。0: どこまでも */
} RmSliceBlade;

/* 斬れるのは部品「斬れる」の付いた物だけ (斬れる回数の内で)。斬ると、元の物が裏のかけら・新しい物が表のかけらになり、
   両方のスクリプトの OnEvent に "Sliced" が届く (e.entity: もう片方・e.number: 何回目)。 */
typedef struct RmSliceApi {
    /* entity を斬る。1: 斬れた (*front: 新しい物・*back: entity)。0: 斬れない (刃が外れた・斬れる部品が無い・回数を使い切った) */
    int (*cut)(void* ctx, uint64_t entity, const RmSliceBlade* blade, uint64_t* front, uint64_t* back);
    /* 刃の範囲に入る斬れる物すべてを斬る。斬れた数。pieces (null 可): 表・裏の順に 2 つずつ、maxPieces 個まで */
    int32_t (*cutAll)(void* ctx, const RmSliceBlade* blade, uint64_t* pieces, int32_t maxPieces);
    /* 部品「刃」の物 bladeEntity の面で斬る (刃の「斬る物」があればそれだけ)。斬れた数。pieces は cutAll と同じ */
    int32_t (*cutWith)(void* ctx, uint64_t bladeEntity, uint64_t* pieces, int32_t maxPieces);
    /* 何回斬ってできたかけらか (0: 斬っていない元の物)。-1: 部品「斬れる」が無い */
    int32_t (*cuts)(void* ctx, uint64_t entity);
} RmSliceApi;

#ifdef __cplusplus
}
#endif
