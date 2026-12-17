/* RM Engine - スクリプト API のデカール部分 (プラグイン デカール が提供する)。RmAbi.h と同じ素の C。
 * スクリプトが include するのは RMDecals.h で、これではない。変えたらバージョンを上げる。 */
#pragma once

#include <stdint.h>

#define RM_PART_DECALS "rm_engine.decals.decals"
#define RM_PART_DECALS_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RmDecalsApi {
    /* `look` (部品「デカール」を持つエンティティ: 見本) の絵と欄で、点 `at` に面の向き `normal` を上にして貼る。
       spin: 面の向きの回りに回す度。scale: 大きさの倍率 (見本の「大きさ」に掛ける)。貼った: 1 (見本が無い: 0)。 */
    int (*stamp)(void* ctx, uint64_t look, const float at[3], const float normal[3], float spin, float scale);
    /* `look` で貼った物をみな消す。 */
    void (*clear)(void* ctx, uint64_t look);
    /* `look` で貼って、今残っている数。 */
    uint32_t (*count)(void* ctx, uint64_t look);
} RmDecalsApi;

#ifdef __cplusplus
}
#endif
