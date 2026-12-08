#pragma once
// すり抜け (片側からだけ当たる) の「受け止める側」をワールドの向きにする式 (docs/ONE_WAY.md 5 章: 1 か所)。純粋。
// Play の当たり (物理ワールド)・キャラクター・シーンビューの矢印が同じこれを使う。
//
//   OneWayUpOf      この物から見た受け止める側 (長さ 1。長さ 0・NaN: 上)
//   OneWayUpWorld   それを物の枠 (JointMath.h の JointFrame = Shapes.h の JointFrameOf) でワールドに (作れない: 上)

#include "base/Math.h"
#include "rm_engine/physics/runtime/JointMath.h"

namespace rm::physics {

inline Vec3 OneWayUpOf(Vec3 local) { return JointNormalized(local).value_or(Vec3{0, 1, 0}); }
inline Vec3 OneWayUpOf(Vec2 local) { return OneWayUpOf(Vec3{local.x, local.y, 0}); }

inline Vec3 OneWayUpWorld(const JointFrame& frame, Vec3 local) { return ToWorldDirection(frame, OneWayUpOf(local)).value_or(Vec3{0, 1, 0}); }
inline Vec3 OneWayUpWorld(const JointFrame& frame, Vec2 local) { return OneWayUpWorld(frame, Vec3{local.x, local.y, 0}); }

}  // namespace rm::physics
