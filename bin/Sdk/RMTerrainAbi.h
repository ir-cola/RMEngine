/* RM Engine - スクリプト API の地形の部分 (ゲーム制作 × 地形が提供する)。RmAbi.h と同じ素の C。
 * スクリプトはこれでなく RMTerrain.h を include する。部分ごとに版があり、部分を変えたら版を上げる。
 *
 * at: ワールドの点 {x, y, z} (x と z を使う)。地面 = シーンに置いた地形 (有効な部品「地形」) の三角形 (描く三角形と同じ)。
 * いくつもの地形が重なる所は一番高い地面。地形の外・穴は地面なし (0 を返し、何も書かない)。
 * 版 2 (段階 4): 層 (layerAt・layerWeight) を足した。版 1 の表は版 2 の表の頭 (同じ関数が同じ場所: 今も渡す)。
 * 版 3 (段階 10): 地形を変える (shape) を足した。版 1・2 の表も、版 3 の表の頭。
 * 版 4: 草を描く距離 (grassDistance) を足した。版 1..3 の表も、版 4 の表の頭。 */
#pragma once

#include <stdint.h>

#define RM_PART_TERRAIN "rm_engine.game_x_terrain.terrain"
#define RM_PART_TERRAIN_VERSION 4u

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RmTerrainApi {
    /* 地面があれば 1 と、height (ワールドの Y)・normal (面の上向き、長さ 1)。どちらも NULL でよい。 */
    int (*groundAt)(void* ctx, const float at[3], float* height, float normal[3]);
    /* 版 2: 地面のある所の一番濃い層の名前 (UTF-8) を out に写し (cap バイトで切り、0 で終える)、名前の長さ (バイト。0 終端を
       除く) を返す。地面が無い: -1 (何も書かない)。名前の無い層は空の名前。 */
    int (*layerAt)(void* ctx, const float at[3], char* out, uint32_t cap);
    /* 版 2: 地面のある所の、名前 name (UTF-8) の層の濃さ (0..1。その点の層の濃さの合計は 1)。地面が無い・その名前の層が無い: 0。 */
    float (*layerWeight)(void* ctx, const float at[3], const char* name);
    /* 版 3: 地形を変える (Play の間だけ。Play を止める・シーンを切り替えると元に戻る。ファイルには書かない)。エディターの筆と
       同じ式。tool: 0 上げる・1 下げる (amount: 真ん中の量 m)・2 ならす (amount: 強さ 0..1)・3 平らにする (amount: 強さ 0..1、
       height: その高さ = ワールドの Y)・4 穴を開ける・5 穴を埋める。at: 筆の真ん中 (x と z)、radius: 半径 (m)。
       何か変わった: 1。地形が無い・何も変わらない: 0。 */
    int (*shape)(void* ctx, int tool, const float at[3], float radius, float amount, float height);
    /* 版 4: シーンの地形 (有効な部品「地形」全部) の「草を描く距離」(m) を変える (Play の間だけ。シーンを読み直すと元に戻る)。
       meters が負か数でない: 変えない。今の距離 (変えた後。いくつもあれば最初の地形) を返す。地形が無い: -1。 */
    float (*grassDistance)(void* ctx, float meters);
} RmTerrainApi;

#ifdef __cplusplus
}
#endif
