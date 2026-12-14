#pragma once
// 物理 - ほかのプラグインが Jolt を直に使う所 (乗り物の VehicleConstraint: plugins/rm_engine/vehicles)。
// このヘッダーは Jolt の型を見せる: include するのは、Jolt を使うプラグインの .cpp だけ (ヘッダーには書かない。
// PhysicsWorld.h は Jolt を見せないまま)。物体は物理のもの: 付けた拘束は物理が物体と一緒に外す (Attach)。

#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"

// Jolt のヘッダーは /W4 で警告を 0 に保つ対象ではない。
#pragma warning(push, 0)
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Constraints/Constraint.h>
#include <Jolt/Physics/PhysicsStepListener.h>
#include <Jolt/Physics/PhysicsSystem.h>
#pragma warning(pop)

namespace rm::physics {

struct JoltAccess {
    // シーンの物理の Jolt の世界。
    static JPH::PhysicsSystem& System(PhysicsWorld& world);
    // 物 `entity` の動く剛体の Jolt の物体 (まだ無ければ作る)。無効: 動く剛体が無い (剛体かコライダーが無い・
    // 動き方が「動く」でない・2D の物)。
    static JPH::BodyID DynamicBody(PhysicsWorld& world, game_production::Scene& scene, int entity);
    // 動く物のレイヤー (どれとも当たる。乗り物のタイヤが地面を調べるときに)。
    static JPH::ObjectLayer MovingLayer();
    // 拘束 `c` を物理に入れ、物 `entity` の物体と一緒に持たせる: 物体を消す・作り直す前と Play の終わりに、物理が外す
    // (`listener` も外す: VehicleConstraint のように毎ステップ動く拘束。null: 無い)。外れたかは Attached で見る。
    static void Attach(PhysicsWorld& world, int entity, const JPH::Ref<JPH::Constraint>& c, JPH::PhysicsStepListener* listener);
    // 自分で外す (付いていなければ何もしない)。
    static void Detach(PhysicsWorld& world, const JPH::Constraint* c);
    // まだ付いているか (物体と一緒に外れた: false)。
    static bool Attached(const PhysicsWorld& world, const JPH::Constraint* c);
};

}  // namespace rm::physics
