/* RM Engine - スクリプトの API の乗り物の部分 (プラグイン 乗り物 が提供する)。RmAbi.h と同じ素の C。
 * スクリプトは RMVehicle.h を include する。これは直接 include しない。この部分は自分のバージョンを持つ:
 * 変えたらそのバージョンを上げる (RM_ABI_VERSION は変えない)。 */
#pragma once

#include <stdint.h>

#define RM_PART_VEHICLE "rm_engine.vehicles.vehicle"
#define RM_PART_VEHICLE_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

/* 乗り物の今の様子 (直近の物理の刻みの後)。 */
typedef struct RmVehicleState {
    float speed;        /* 前向きの速さ (m/s。バックは -) */
    float rpm;          /* エンジンの回転数 */
    int32_t gear;       /* 今のギア (1..: 前・-1: バック・0: ニュートラル) */
    int32_t wheelsOnGround; /* 地面に着いているタイヤの数 */
    int32_t running;    /* 1: 物理の中で動いている (剛体・コライダー・タイヤがそろった) */
    int32_t kind;       /* 0: 車・1: バイク・2: 飛行機・3: 自転車 */
    float throttle;     /* 飛行機: 今の推力 0..1 */
    float altitude;     /* 飛行機: 重心の世界の Y (m) */
    uint64_t driver;    /* 乗っている人 (0: いない) */
} RmVehicleState;

/* 部品「乗り物」の無い物には、どれも 0 を返す (out は 0)。 */
typedef struct RmVehicleApi {
    /* 運転: forward -1..1 (アクセル + / バック -)、right -1..1 (ハンドル。+ が右)、brake 0..1、handBrake 0..1。
       変えるまで続く (毎フレーム入れ直してよい)。 */
    int (*setInput)(void* ctx, uint64_t entity, float forward, float right, float brake, float handBrake);
    /* ギアが「手で替える」のとき入れるギア (1..: 前・-1: バック・0: ニュートラル)。 */
    int (*setGear)(void* ctx, uint64_t entity, int32_t gear);
    int (*state)(void* ctx, uint64_t entity, RmVehicleState* out);
    /* 飛行機: throttle 0..1 (推力)、pitch -1..1 (+: 機首を上げる)、roll -1..1 (+: 右へ傾ける)、yaw -1..1 (+: 右を向く。
       地上では前のタイヤのハンドルも)。地上のブレーキは setInput の brake。変えるまで続く。 */
    int (*setFlight)(void* ctx, uint64_t entity, float throttle, float pitch, float roll, float yaw);
    /* 乗る・降りる (次のフレームの初めに): rider を乗り物の座席へ / 乗っている人を降りる位置へ。0: 頼めない
       (乗り物でない・もう誰か乗っている・乗る人が無い)。 */
    int (*board)(void* ctx, uint64_t entity, uint64_t rider);
    int (*leave)(void* ctx, uint64_t entity);
    /* rider が乗っている (か、乗ると頼んだ) 乗り物。0: 無い。 */
    uint64_t (*ridingIn)(void* ctx, uint64_t rider);
    /* (x, y, z) から乗り物の中心まで reach m 以内の、一番近い、誰も乗っていない乗り物。0: 無い。 */
    uint64_t (*nearestFree)(void* ctx, float x, float y, float z, float reach);
} RmVehicleApi;

#ifdef __cplusplus
}
#endif
