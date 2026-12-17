/* RM Engine - スクリプトの API の 3D の部分 (ゲーム制作 × 3D が与える)。RmAbi.h と同じ素の C。
 * スクリプトが include するのは RM3D.h で、これではない。部分ごとに版を持つ: 部分を変えたら版を上げる。 */
#pragma once

#include <stdint.h>

#define RM_PART_TRANSFORM3D "rm_engine.game_x_3d.transform"
#define RM_PART_TRANSFORM3D_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

/* which: 0 = 位置, 1 = 回転 (度。X -> Y -> Z), 2 = スケール。親の中での値 (インスペクターの
   ローカル が見せるもの)。どれもエンティティに Transform が無ければ 0 を返す。 */
typedef struct RmTransform3DApi {
    int (*get)(void* ctx, uint64_t entity, int which, float out[3]);
    int (*set)(void* ctx, uint64_t entity, int which, const float value[3]);
    /* ワールドでの位置 (親の Transform も含める)。 */
    int (*worldPosition)(void* ctx, uint64_t entity, float out[3]);
} RmTransform3DApi;

/* 版 2: 同じものと、ワールド。ワールドの値を設定すると、親の下でその物がワールドのそこに来るように
   Transform を変える (インスペクターの ワールド と同じ)。 */
#define RM_PART_TRANSFORM3D_VERSION2 2u
typedef struct RmTransform3DApi2 {
    int (*get)(void* ctx, uint64_t entity, int which, float out[3]);
    int (*set)(void* ctx, uint64_t entity, int which, const float value[3]);
    int (*worldPosition)(void* ctx, uint64_t entity, float out[3]);
    /* ワールド行列: 列優先の 4x4 (out[col * 4 + row]。位置は out[12..14])。 */
    int (*worldMatrix)(void* ctx, uint64_t entity, float out[16]);
    int (*setWorldPosition)(void* ctx, uint64_t entity, const float position[3]);
    int (*worldRotation)(void* ctx, uint64_t entity, float outDegrees[3]);
    int (*setWorldRotation)(void* ctx, uint64_t entity, const float degrees[3]);
    /* その +Z (カメラが見る向き) が `target` (ワールド) を向くように回し、Y をできるだけ `up` に近づける。 */
    int (*lookAt)(void* ctx, uint64_t entity, const float target[3], const float up[3]);
} RmTransform3DApi2;

/* デバッグ描画 (RM3D.h の rm::Debug): スクリプトが何をしているか見るための線。動いている間は
   エディターが出し、書き出したゲームでは何もしない。seconds <= 0: このフレームだけ。color: r g b a。 */
#define RM_PART_DEBUG3D "rm_engine.game_x_3d.debug"
#define RM_PART_DEBUG3D_VERSION 1u

typedef struct RmDebug3DApi {
    void (*line)(void* ctx, const float a[3], const float b[3], const float color[4], float seconds);
    void (*box)(void* ctx, const float center[3], const float size[3], const float color[4], float seconds);
    void (*sphere)(void* ctx, const float center[3], float radius, const float color[4], float seconds);
    void (*ray)(void* ctx, const float origin[3], const float direction[3], float length, const float color[4], float seconds);
} RmDebug3DApi;

/* シーンの 空 (地球の空): その 時刻 (0 .. 24)。シーンに空が無ければどれも 0 を返す。(天候も持っていた
   版 1 は無くなった: 天候はプラグイン 天候のもの - RMWeather.h。) */
#define RM_PART_SKY3D "rm_engine.game_x_3d.sky"
#define RM_PART_SKY3D_VERSION2 2u

typedef struct RmSky3DApi2 {
    int (*setHour)(void* ctx, float hour);
    int (*hour)(void* ctx, float* out);
} RmSky3DApi2;

/* カメラ (RM3D.h の rm::Camera)。持たないエンティティでは has: 0、ほかは 0 を返すか何もしない。値は Play のシーンの
   もの (保存しない)。数はインスペクターの欄の範囲に収める。 */
#define RM_PART_CAMERA3D "rm_engine.game_x_3d.camera"
#define RM_PART_CAMERA3D_VERSION 1u
#define RM_CAMERA3D_FIELD_OF_VIEW 0  /* 画角 (度。透視のとき) */
#define RM_CAMERA3D_ORTHO_SIZE 1     /* 見える大きさ (平行投影のとき。画面の縦に映る長さの半分) */
#define RM_CAMERA3D_NEAR 2           /* 近い面 */
#define RM_CAMERA3D_FAR 3            /* 遠い面 */

typedef struct RmCamera3DApi {
    int (*has)(void* ctx, uint64_t entity);
    float (*get)(void* ctx, uint64_t entity, int which); /* which: RM_CAMERA3D_* */
    void (*set)(void* ctx, uint64_t entity, int which, float value);
    int (*orthographic)(void* ctx, uint64_t entity);
    void (*setOrthographic)(void* ctx, uint64_t entity, int on);
    /* 自分の背景の色を使うとき 1 (out: その色。使わないときもその欄の色)。setBackground は「自分の背景の色を使う」も入れる。 */
    int (*background)(void* ctx, uint64_t entity, float out[4]);
    void (*setBackground)(void* ctx, uint64_t entity, const float color[4]);
    void (*useGameBackground)(void* ctx, uint64_t entity); /* 「自分の背景の色を使う」を外す */
    /* 揺らす: 映すときだけ位置と少しの回転をずらす (Transform は変えない)。strength: 一番強いときのずれ (単位)。
       seconds 秒で弱まって 0 に。揺れている間にまた呼ぶと、今の揺れより強いときだけ置き換える。 */
    void (*shake)(void* ctx, uint64_t entity, float strength, float seconds);
    void (*stopShake)(void* ctx, uint64_t entity);
    float (*shaking)(void* ctx, uint64_t entity); /* 今の揺れの強さ (0: 揺れていない) */
    /* 向け続ける: 外すまで毎フレーム、その +Z を target (0 なら point。ワールド) へ向ける (Transform の回転を変える)。 */
    void (*keepLookingAt)(void* ctx, uint64_t entity, uint64_t target, const float point[3]);
    void (*stopLooking)(void* ctx, uint64_t entity);
    int (*looking)(void* ctx, uint64_t entity);
    /* ゲームの画面 (DIP、左上が 0、y は下向き。カメラが画面全体に映すとき) との行き来。揺れは含めない。
       worldToScreen: out[2] = カメラからの奥行き (前が +)。0: カメラの後ろ (out は 0)。
       screenRay: その点を通る光線 (direction は長さ 1)。 */
    int (*worldToScreen)(void* ctx, uint64_t entity, const float world[3], float out[3]);
    int (*screenRay)(void* ctx, uint64_t entity, const float screen[2], float origin[3], float direction[3]);
} RmCamera3DApi;

/* 光 (RM3D.h の rm::Light)。持たないエンティティでは has: 0、ほかは 0 を返すか何もしない。 */
#define RM_PART_LIGHT3D "rm_engine.game_x_3d.light"
#define RM_PART_LIGHT3D_VERSION 1u
#define RM_LIGHT3D_INTENSITY 0  /* 強さ */
#define RM_LIGHT3D_RANGE 1      /* 届く距離 (点光源とスポット) */
#define RM_LIGHT3D_SPOT_ANGLE 2 /* 円すいの角度 (度。スポット) */

typedef struct RmLight3DApi {
    int (*has)(void* ctx, uint64_t entity);
    int (*kind)(void* ctx, uint64_t entity); /* 0 平行光、1 点光源、2 スポット */
    void (*setKind)(void* ctx, uint64_t entity, int kind);
    int (*color)(void* ctx, uint64_t entity, float out[4]);
    void (*setColor)(void* ctx, uint64_t entity, const float color[4]);
    float (*get)(void* ctx, uint64_t entity, int which); /* which: RM_LIGHT3D_* */
    void (*set)(void* ctx, uint64_t entity, int which, float value);
    int (*enabled)(void* ctx, uint64_t entity); /* 「点ける」 */
    void (*setEnabled)(void* ctx, uint64_t entity, int on);
    int (*castShadows)(void* ctx, uint64_t entity);
    void (*setCastShadows)(void* ctx, uint64_t entity, int on);
} RmLight3DApi;

#ifdef __cplusplus
}
#endif
