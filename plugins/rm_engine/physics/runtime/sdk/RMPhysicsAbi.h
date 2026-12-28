/* RM Engine - スクリプトの API の物理の部分 (プラグイン 物理 が提供する)。RmAbi.h と同じ素の C。
 * スクリプトは RMPhysics.h を include する。これは直接 include しない。この部分は自分のバージョンを持つ:
 * 変えたらそのバージョンを上げる (RM_ABI_VERSION は変えない: OnHit / OnTriggerEnter / OnTriggerExit のフックは RmAbi.h にある)。 */
#pragma once

#include <stdint.h>

#define RM_PART_PHYSICS "rm_engine.physics.physics"
#define RM_PART_PHYSICS_VERSION 1u

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RmRayHit {
    uint64_t entity; /* 当たったもの (0: なし) */
    float point[3];
    float normal[3];
    float distance;
} RmRayHit;

/* ベクトルはワールドの float 3 つ (2D のゲーム: z = 0)。エンティティに体がない (コライダーがない、切ってある)
   か、呼び出しが合わない (動かないものに力をかける) ときは、どれも 0 を返す。 */
typedef struct RmPhysicsApi {
    int (*addForce)(void* ctx, uint64_t entity, const float force[3], int impulse); /* impulse: 1 = すぐ (N·s)、0 = 次のステップの間 (N) */
    int (*getVelocity)(void* ctx, uint64_t entity, float out[3]);
    int (*setVelocity)(void* ctx, uint64_t entity, const float velocity[3]);
    int (*raycast)(void* ctx, const float origin[3], const float direction[3], float maxDistance, RmRayHit* hit); /* 1: 当たった */
    /* キャラクター */
    int (*characterMove)(void* ctx, uint64_t entity, const float velocity[3]); /* 歩く速さ (水平の部分)。変えるまで続く */
    int (*characterJump)(void* ctx, uint64_t entity, float speed);              /* 地面にいるとき (次のステップで) */
    int (*characterGrounded)(void* ctx, uint64_t entity);
    int (*characterGroundNormal)(void* ctx, uint64_t entity, float out[3]);    /* 0: 何にも立っていない */
} RmPhysicsApi;

/* 物理、版 2: 版 1 のすべて (先頭に同じ並びで) と、自分を除くレイ・球を飛ばす・キャラクターの跳び方 (簡易移動 / 簡易カメラ)。
 * ignore: そのエンティティの体には当たらない (0: 除かない。自分のキャラクターの内側の体から飛ばすとき)。 */
#define RM_PART_PHYSICS_VERSION2 2u
typedef struct RmPhysicsApi2 {
    RmPhysicsApi v1;
    int (*raycastIgnoring)(void* ctx, const float origin[3], const float direction[3], float maxDistance, uint64_t ignore, RmRayHit* hit);
    /* 半径 radius の球を origin から direction へ動かして、最初に当たるもの (トリガーは除く)。distance: 球の中心が
       動けた距離。始めから重なっているもの: distance 0 (TPS のカメラを壁の手前に引くため)。 */
    int (*sphereCast)(void* ctx, const float origin[3], const float direction[3], float radius, float maxDistance, uint64_t ignore, RmRayHit* hit);
    /* キャラクターを上へ速さ upSpeed で跳ばす (地面にいなくても: 空中ジャンプ・コヨーテタイム)。次のステップで。 */
    int (*characterLaunch)(void* ctx, uint64_t entity, float upSpeed);
    /* 立っている物の速さ (動く床)。0: 何にも立っていない (out は 0)。 */
    int (*characterGroundVelocity)(void* ctx, uint64_t entity, float out[3]);
    /* そのキャラクターにかかる重力 (シーンの 重力 × キャラクターの 重力の倍率、m/s²)。 */
    int (*characterGravity)(void* ctx, uint64_t entity, float out[3]);
} RmPhysicsApi2;

/* 物理、版 3: 版 2 のすべて (先頭に同じ並びで) と、関節 (部品「関節」。docs/PHYSICS_JOINTS.md)。
 * n: その物の何番目の関節か (0 から)。そんな関節が無いときは 0 を返す (out は 0)。 */
#define RM_PART_PHYSICS_VERSION3 3u
typedef struct RmPhysicsApi3 {
    RmPhysicsApi2 v2;
    int (*jointCount)(void* ctx, uint64_t entity);                                    /* その物の関節の数 */
    int (*jointBreak)(void* ctx, uint64_t entity, int n);                             /* 外す (OnJointBreak は送らない)。0: もう外れている */
    int (*jointBroken)(void* ctx, uint64_t entity, int n);                            /* 1: 外れた */
    int (*jointSetMotorSpeed)(void* ctx, uint64_t entity, int n, float speed);        /* ヒンジ: 度/秒、スライダー: 長さ/秒 */
    int (*jointSetMotorTarget)(void* ctx, uint64_t entity, int n, float target);      /* ヒンジ: 度、スライダー: 長さ */
    int (*jointAngle)(void* ctx, uint64_t entity, int n, float* out);                 /* ヒンジの今の角度 (度。Play の始めが 0) */
    int (*jointPosition)(void* ctx, uint64_t entity, int n, float* out);              /* スライダーの今の位置 (Play の始めが 0) */
} RmPhysicsApi3;

/* 物理、版 4: 版 3 のすべて (先頭に同じ並びで) と、下に降りる (すり抜け。docs/ONE_WAY.md)。 */
#define RM_PART_PHYSICS_VERSION4 4u
typedef struct RmPhysicsApi4 {
    RmPhysicsApi3 v3;
    /* その物 (キャラクターか剛体) は 0.3 秒、すり抜けの形 (片側からだけ当たるコライダー・すり抜け床のタイル) を通り抜ける。
       0: 体もキャラクターも無い。 */
    int (*dropThrough)(void* ctx, uint64_t entity);
} RmPhysicsApi4;

/* 物理、版 5: 版 4 のすべて (先頭に同じ並びで) と、回る・重なり・眠る・重力・壁の手前で止まる移動 (2026-12-10)。
 * 角度は度 (回転の速さ: 度/秒、ワールドの軸のまわり)。トルクは N·m、角の力積は N·m·s。 */
#define RM_PART_PHYSICS_VERSION5 5u
typedef struct RmPhysicsApi5 {
    RmPhysicsApi4 v4;
    int (*addTorque)(void* ctx, uint64_t entity, const float torque[3], int impulse);   /* impulse: 1 = すぐ (N·m·s)、0 = 次のステップの間 (N·m) */
    int (*addForceAtPoint)(void* ctx, uint64_t entity, const float force[3], const float point[3], int impulse); /* point: ワールド */
    int (*getAngularVelocity)(void* ctx, uint64_t entity, float out[3]);                /* 度/秒。0: 剛体が無い (out は 0) */
    int (*setAngularVelocity)(void* ctx, uint64_t entity, const float degreesPerSecond[3]);
    int (*isSleeping)(void* ctx, uint64_t entity);                                      /* 1: 眠っている */
    int (*wakeUp)(void* ctx, uint64_t entity);                                          /* 0: 起こせる体が無い */
    int (*getGravity)(void* ctx, float out[3]);                                         /* シーンの「重力」(m/s²) */
    int (*setGravity)(void* ctx, const float gravity[3]);                               /* Play 中のシーンの「重力」を変える (次のステップから) */
    /* 球に重なる物。見つけた数を返し、out に max 個まで入れる (エンティティの番号の順)。ignore: 除く物 (0: 除かない)。
       triggers: 1 = トリガーも入れる。 */
    int (*overlapSphere)(void* ctx, const float center[3], float radius, uint64_t ignore, int triggers, uint64_t* out, int max);
    /* 形を投げて position へ動かす (壁の手前で止まる)。0: 物が無い、1: 着いた、2: 途中で当たって止まった (hit に止めた物)。 */
    int (*moveTo)(void* ctx, uint64_t entity, const float position[3], RmRayHit* hit);
} RmPhysicsApi5;

/* 物理、版 6: 版 5 のすべて (先頭に同じ並びで) と、キャラクターの大きさ・縦の速さ (簡易移動 (2D 横から) の壁ジャンプ・
 * 壁で滑り落ちる・押す長さでジャンプの高さ。docs/NEXT_DESIGN.md 6-d)。 */
#define RM_PART_PHYSICS_VERSION6 6u
typedef struct RmPhysicsApi6 {
    RmPhysicsApi5 v5;
    /* キャラクターの体の大きさ: out[0] = 半径、out[1] = 足から頭までの高さ (部品の値に下限を掛けたもの)。0: キャラクターでない。 */
    int (*characterSize)(void* ctx, uint64_t entity, float out[2]);
    /* 次のステップの縦の速さを speed (m/s。上が +、下向きも入れられる) にする。地面に関係なく。0: キャラクターでない。 */
    int (*characterSetVerticalSpeed)(void* ctx, uint64_t entity, float speed);
} RmPhysicsApi6;

/* 物理、版 7: 版 6 のすべて (先頭に同じ並びで) と、重力の場 (部品「重力の場」。docs/GRAVITY.md。2026-12-17)。 */
#define RM_PART_PHYSICS_VERSION7 7u
/* gravityAt の返り値: どの形の場から来た重力か。 */
#define RM_GRAVITY_FROM_SCENE 0     /* 場の外 (シーンの重力) */
#define RM_GRAVITY_FROM_DIRECTION 1 /* 形「向き」 */
#define RM_GRAVITY_FROM_POINT 2     /* 形「点」 */
#define RM_GRAVITY_FROM_LINE 3      /* 形「線」 */
#define RM_GRAVITY_FROM_SURFACE 4   /* 形「面」 */
#define RM_GRAVITY_FROM_OUTWARD 5   /* 形「外へ」 */
typedef struct RmPhysicsApi7 {
    RmPhysicsApi6 v6;
    /* position の重力 (m/s²。重力の倍率を掛ける前)。返り値は RM_GRAVITY_FROM_*。field: その場の物 (シーン: 0。null 可)。 */
    int (*gravityAt)(void* ctx, const float position[3], float out[3], uint64_t* field);
    /* キャラクターの上の向き (長さ 1)。0: キャラクターでない (out は 0, 1, 0)。 */
    int (*characterUp)(void* ctx, uint64_t entity, float out[3]);
    /* 部品「重力の場」の「有効」を変える (次のステップから)。0: 重力の場が無い。 */
    int (*setGravityFieldEnabled)(void* ctx, uint64_t entity, int enabled);
    /* 1: 有効。0: 切ってある・重力の場が無い。 */
    int (*gravityFieldEnabled)(void* ctx, uint64_t entity);
} RmPhysicsApi7;

/* 物理、版 8: 版 7 のすべて (先頭に同じ並びで) と、当たった所の材質 (地面の種類) つきのレイ (docs/TERRAIN.md。足音・砂ぼこり)。
 * material: 当たった所の材質の番号 (地形: そのマスの一番濃い層の場所 0〜。材質の無い物: -1)。
 * name: 材質の名前 (地形: 層の名前。部品のコライダーは後で「物の性質」の名前。今は空) を capacity バイトまで (終わりに 0)。
 * nameLength: 名前の長さ (終わりの 0 を除く)。capacity 以上なら名前は途中で切ってある (大きな入れ物でもう一度呼ぶ)。
 * ignore: そのエンティティの体には当たらない (0: 除かない)。当たらない: 0 (material と name は変えない)。 */
#define RM_PART_PHYSICS_VERSION8 8u
typedef struct RmPhysicsApi8 {
    RmPhysicsApi7 v7;
    int (*raycastMaterial)(void* ctx, const float origin[3], const float direction[3], float maxDistance, uint64_t ignore, RmRayHit* hit,
                           int32_t* material, char* name, uint32_t capacity, uint32_t* nameLength);
} RmPhysicsApi8;

/* 物理、版 9: 版 8 のすべて (先頭に同じ並びで) と、2D の重力の場 (2D の物に付いた部品「重力の場」。2026-12-17)。 */
#define RM_PART_PHYSICS_VERSION9 9u
typedef struct RmPhysicsApi9 {
    RmPhysicsApi8 v8;
    /* 2D の物の position (平面の中) の重力 (2D の場だけを見る)。返り値は RM_GRAVITY_FROM_*。field: その場の物 (null 可)。 */
    int (*gravityAt2D)(void* ctx, const float position[2], float out[2], uint64_t* field);
} RmPhysicsApi9;

/* 物理、版 10: 版 9 のすべて (先頭に同じ並びで) と、当たるレイヤーを選ぶ光線・球・重なり (docs/NEXT_DESIGN.md 20-1。2026-12-27)。
 * layers: bit n = n 番のレイヤー (rm::LayerIndex。0: 既定)。全部: 0xFFFFFFFF。 */
#define RM_PART_PHYSICS_VERSION10 10u
typedef struct RmPhysicsApi10 {
    RmPhysicsApi9 v9;
    /* レイヤーの名前 ("": 既定) の印。一覧に無い名前: 0 (コンソールに 1 度知らせる)。 */
    uint32_t (*layerMask)(void* ctx, const char* name);
    /* その物のレイヤーが当たる相手の印 (ゲームの設定の「当たる組み合わせ」)。 */
    uint32_t (*layersHitBy)(void* ctx, uint64_t entity);
    int (*raycastLayers)(void* ctx, const float origin[3], const float direction[3], float maxDistance, uint64_t ignore, uint32_t layers, RmRayHit* hit,
                         int32_t* material, char* name, uint32_t capacity, uint32_t* nameLength); /* raycastMaterial と同じ + layers */
    int (*sphereCastLayers)(void* ctx, const float origin[3], const float direction[3], float radius, float maxDistance, uint64_t ignore, uint32_t layers,
                            RmRayHit* hit);
    int (*overlapSphereLayers)(void* ctx, const float center[3], float radius, uint64_t ignore, int triggers, uint32_t layers, uint64_t* out, int max);
} RmPhysicsApi10;

#ifdef __cplusplus
}
#endif
