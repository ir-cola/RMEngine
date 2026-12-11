#pragma once
// すり抜け (片側からだけ当たる) の「受け止める側」をワールドの向きにする式 (docs/ONE_WAY.md 5 章: 1 か所)。純粋。
// Play の当たり (物理ワールド)・キャラクター・シーンビューの矢印が同じこれを使う。
//
//   OneWayUpOf      この物から見た受け止める側 (長さ 1。長さ 0・NaN: 上)
//   OneWayUpWorld   それを物の枠 (JointMath.h の JointFrame = Shapes.h の JointFrameOf) でワールドに (作れない: 上)
//   OneWayBodyAccepts / OneWayCharacterAccepts   その当たりを受け止めるか (物理ワールドの当たりの確かめがこれだけを使う)

#include "base/Math.h"
#include "rm_engine/physics/runtime/JointMath.h"

#include <cmath>

namespace rm::physics {

inline Vec3 OneWayUpOf(Vec3 local) { return JointNormalized(local).value_or(Vec3{0, 1, 0}); }
inline Vec3 OneWayUpOf(Vec2 local) { return OneWayUpOf(Vec3{local.x, local.y, 0}); }

inline Vec3 OneWayUpWorld(const JointFrame& frame, Vec3 local) { return ToWorldDirection(frame, OneWayUpOf(local)).value_or(Vec3{0, 1, 0}); }
inline Vec3 OneWayUpWorld(const JointFrame& frame, Vec2 local) { return OneWayUpWorld(frame, Vec3{local.x, local.y, 0}); }

// --- 当たってよいかの決まり (docs/ONE_WAY.md 3 章。`up` はワールドの受け止める側、長さ 1) ---------------------------------
inline constexpr float kOneWayCosine = 0.5f;     // 当たる向きが受け止める側から 60 度以内
inline constexpr float kOneWayApproach = 0.5f;   // 相手が受け止める側へこれより速く動いていたら通す (m/s。相手の速さ - 形の速さ)
inline constexpr float kOneWayDepth = 0.25f;     // 剛体: これより深いめり込みは通す (下から半分入った物を押し上げない)
inline constexpr float kOneWayFeet = 0.25f;      // キャラクター: 体の一番 -up の所からこの距離までの当たりだけ受け止める
inline constexpr float kDropThroughSeconds = 0.3f;  // DropThrough: すり抜けの形を通り抜ける時間 (Play の時間)

// 剛体と剛体。`normal`: 形から相手へ (長さ 1)。`relative`: 相手の速さ - 形の速さ。`depth`: めり込み。
inline bool OneWayBodyAccepts(Vec3 up, Vec3 normal, Vec3 relative, float depth) {
    return JointDot(normal, up) > kOneWayCosine && JointDot(relative, up) <= kOneWayApproach && depth <= kOneWayDepth;
}

// 立ったカプセル (真ん中 `center`・軸の向き `axis` (長さ 1)・まっすぐな部分の半分 `halfHeight`・半径 `radius`) の、
// `up` で測った一番低い所 (dot(点, up) の最小)。上向き・Y の軸なら足元の高さ。
inline float CapsuleLowestAlong(Vec3 center, Vec3 axis, float halfHeight, float radius, Vec3 up) {
    return JointDot(center, up) - halfHeight * std::fabs(JointDot(axis, up)) - radius;
}

// キャラクター。`normal`: 形からキャラクターへ (長さ 1)。`relative`: キャラクターの速さ - 当たった所の速さ。
// `point`: 当たった所 (ワールド)。`lowest`: キャラクターの形の、`up` で測った一番低い所 (CapsuleLowestAlong)。
// 上向きなら前の決まり (足元の高さ + 0.25 より下の当たりだけ) と同じ。
inline bool OneWayCharacterAccepts(Vec3 up, Vec3 normal, Vec3 relative, Vec3 point, float lowest) {
    return JointDot(normal, up) > kOneWayCosine && JointDot(relative, up) <= kOneWayApproach && JointDot(point, up) <= lowest + kOneWayFeet;
}

}  // namespace rm::physics
