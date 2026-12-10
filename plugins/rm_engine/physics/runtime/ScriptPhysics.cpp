// スクリプト API の物理の部分 (sdk/RMPhysics.h / RMPhysicsAbi.h): 力、速さ、レイ、キャラクター、関節、下に降りる。再生しているシーンに対して働く。
// RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/physics/runtime/ScriptPhysics.h"

#include "rm_engine/physics/runtime/Joint.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/physics/runtime/sdk/RMPhysicsAbi.h"

#include <limits>

namespace rm::physics {

namespace {

game_production::Scene* SceneOf(void* ctx) { return static_cast<game_production::ScriptWorld*>(ctx)->scene; }

bool IdOk(uint64_t id) { return id != 0 && id <= static_cast<uint64_t>(std::numeric_limits<int>::max()); }

int AddForceApi(void* ctx, uint64_t e, const float f[3], int impulse) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).AddForce(*s, static_cast<int>(e), {f[0], f[1], f[2]}, impulse != 0) ? 1 : 0;
}

int GetVelocityApi(void* ctx, uint64_t e, float out[3]) {
    game_production::Scene* s = SceneOf(ctx);
    if (!s || !IdOk(e)) return 0;
    const auto v = WorldOf(*s).Velocity(*s, static_cast<int>(e));
    if (!v) return 0;
    out[0] = v->x, out[1] = v->y, out[2] = v->z;
    return 1;
}

int SetVelocityApi(void* ctx, uint64_t e, const float v[3]) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).SetVelocity(*s, static_cast<int>(e), {v[0], v[1], v[2]}) ? 1 : 0;
}

int RaycastApi(void* ctx, const float o[3], const float d[3], float maxDistance, RmRayHit* hit) {
    game_production::Scene* s = SceneOf(ctx);
    if (!s) return 0;
    const auto h = WorldOf(*s).Raycast({o[0], o[1], o[2]}, {d[0], d[1], d[2]}, maxDistance);
    if (!h) return 0;
    if (hit) {
        hit->entity = static_cast<uint64_t>(std::max(h->entity, 0));
        hit->point[0] = h->point.x, hit->point[1] = h->point.y, hit->point[2] = h->point.z;
        hit->normal[0] = h->normal.x, hit->normal[1] = h->normal.y, hit->normal[2] = h->normal.z;
        hit->distance = h->distance;
    }
    return 1;
}

int MoveApi(void* ctx, uint64_t e, const float v[3]) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).Move(*s, static_cast<int>(e), {v[0], v[1], v[2]}) ? 1 : 0;
}

int JumpApi(void* ctx, uint64_t e, float speed) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).Jump(*s, static_cast<int>(e), speed) ? 1 : 0;
}

int GroundedApi(void* ctx, uint64_t e) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).Grounded(static_cast<int>(e)) ? 1 : 0;
}

int GroundNormalApi(void* ctx, uint64_t e, float out[3]) {
    game_production::Scene* s = SceneOf(ctx);
    if (!s || !IdOk(e)) return 0;
    const auto n = WorldOf(*s).GroundNormal(static_cast<int>(e));
    if (!n) return 0;
    out[0] = n->x, out[1] = n->y, out[2] = n->z;
    return 1;
}

constexpr RmPhysicsApi kTable{&AddForceApi, &GetVelocityApi, &SetVelocityApi, &RaycastApi, &MoveApi, &JumpApi, &GroundedApi, &GroundNormalApi};

// 版 2。
void WriteHit(const PhysicsWorld::RayHit& h, RmRayHit* hit) {
    if (!hit) return;
    hit->entity = static_cast<uint64_t>(std::max(h.entity, 0));
    hit->point[0] = h.point.x, hit->point[1] = h.point.y, hit->point[2] = h.point.z;
    hit->normal[0] = h.normal.x, hit->normal[1] = h.normal.y, hit->normal[2] = h.normal.z;
    hit->distance = h.distance;
}

int IgnoreOf(uint64_t e) { return IdOk(e) ? static_cast<int>(e) : 0; }

int RaycastIgnoringApi(void* ctx, const float o[3], const float d[3], float maxDistance, uint64_t ignore, RmRayHit* hit) {
    game_production::Scene* s = SceneOf(ctx);
    if (!s) return 0;
    const auto h = WorldOf(*s).Raycast({o[0], o[1], o[2]}, {d[0], d[1], d[2]}, maxDistance, IgnoreOf(ignore));
    if (!h) return 0;
    WriteHit(*h, hit);
    return 1;
}

int SphereCastApi(void* ctx, const float o[3], const float d[3], float radius, float maxDistance, uint64_t ignore, RmRayHit* hit) {
    game_production::Scene* s = SceneOf(ctx);
    if (!s) return 0;
    const auto h = WorldOf(*s).SphereCast({o[0], o[1], o[2]}, {d[0], d[1], d[2]}, radius, maxDistance, IgnoreOf(ignore));
    if (!h) return 0;
    WriteHit(*h, hit);
    return 1;
}

int LaunchApi(void* ctx, uint64_t e, float upSpeed) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).Launch(*s, static_cast<int>(e), {0, upSpeed, 0}) ? 1 : 0;
}

int GroundVelocityApi(void* ctx, uint64_t e, float out[3]) {
    out[0] = out[1] = out[2] = 0;
    game_production::Scene* s = SceneOf(ctx);
    if (!s || !IdOk(e)) return 0;
    const auto v = WorldOf(*s).GroundVelocity(static_cast<int>(e));
    if (!v) return 0;
    out[0] = v->x, out[1] = v->y, out[2] = v->z;
    return 1;
}

int GravityApi(void* ctx, uint64_t e, float out[3]) {
    game_production::Scene* s = SceneOf(ctx);
    if (!s || !IdOk(e)) return 0;
    const auto g = WorldOf(*s).CharacterGravity(*s, static_cast<int>(e));
    if (!g) return 0;
    out[0] = g->x, out[1] = g->y, out[2] = g->z;
    return 1;
}

constexpr RmPhysicsApi2 kTable2{kTable, &RaycastIgnoringApi, &SphereCastApi, &LaunchApi, &GroundVelocityApi, &GravityApi};

// 版 3: 関節。
int JointCountApi(void* ctx, uint64_t e) {
    game_production::Scene* s = SceneOf(ctx);
    const game_production::SceneEntity* x = s && IdOk(e) ? s->Find(static_cast<int>(e)) : nullptr;
    return x ? static_cast<int>(x->CountComponents(reflect::TypeOf<Joint>().name)) : 0;
}

int JointBreakApi(void* ctx, uint64_t e, int n) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).BreakJoint(*s, static_cast<int>(e), n) ? 1 : 0;
}

int JointBrokenApi(void* ctx, uint64_t e, int n) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && PhysicsWorld::JointBroken(*s, static_cast<int>(e), n).value_or(false) ? 1 : 0;
}

int JointSetMotorSpeedApi(void* ctx, uint64_t e, int n, float speed) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).SetJointMotor(*s, static_cast<int>(e), n, JointMotor::Speed, speed) ? 1 : 0;
}

int JointSetMotorTargetApi(void* ctx, uint64_t e, int n, float target) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).SetJointMotor(*s, static_cast<int>(e), n, JointMotor::Target, target) ? 1 : 0;
}

int JointAngleApi(void* ctx, uint64_t e, int n, float* out) {
    if (out) *out = 0;
    game_production::Scene* s = SceneOf(ctx);
    const auto a = s && IdOk(e) ? WorldOf(*s).JointAngle(static_cast<int>(e), n) : std::nullopt;
    if (!a) return 0;
    if (out) *out = *a;
    return 1;
}

int JointPositionApi(void* ctx, uint64_t e, int n, float* out) {
    if (out) *out = 0;
    game_production::Scene* s = SceneOf(ctx);
    const auto p = s && IdOk(e) ? WorldOf(*s).JointPosition(static_cast<int>(e), n) : std::nullopt;
    if (!p) return 0;
    if (out) *out = *p;
    return 1;
}

constexpr RmPhysicsApi3 kTable3{kTable2, &JointCountApi, &JointBreakApi, &JointBrokenApi, &JointSetMotorSpeedApi, &JointSetMotorTargetApi, &JointAngleApi, &JointPositionApi};

// 版 4: 下に降りる (すり抜け)。
int DropThroughApi(void* ctx, uint64_t e) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).DropThrough(*s, static_cast<int>(e)) ? 1 : 0;
}

constexpr RmPhysicsApi4 kTable4{kTable3, &DropThroughApi};

// 版 5: キャラクターの大きさと縦の速さ (簡易移動 (2D 横から))。
int CharacterSizeApi(void* ctx, uint64_t e, float out[2]) {
    out[0] = out[1] = 0;
    game_production::Scene* s = SceneOf(ctx);
    if (!s || !IdOk(e)) return 0;
    const auto size = WorldOf(*s).CharacterSize(*s, static_cast<int>(e));
    if (!size) return 0;
    out[0] = size->x, out[1] = size->y;
    return 1;
}

int SetVerticalSpeedApi(void* ctx, uint64_t e, float speed) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).SetVerticalSpeed(*s, static_cast<int>(e), speed) ? 1 : 0;
}

constexpr RmPhysicsApi5 kTable5{kTable4, &CharacterSizeApi, &SetVerticalSpeedApi};

}  // namespace

const game_production::ScriptApiPart& ScriptPhysicsPart() {
    static const game_production::ScriptApiPart part{RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION, &kTable};
    return part;
}

const game_production::ScriptApiPart& ScriptPhysicsPart2() {
    static const game_production::ScriptApiPart part{RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION2, &kTable2};
    return part;
}

const game_production::ScriptApiPart& ScriptPhysicsPart3() {
    static const game_production::ScriptApiPart part{RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION3, &kTable3};
    return part;
}

const game_production::ScriptApiPart& ScriptPhysicsPart4() {
    static const game_production::ScriptApiPart part{RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION4, &kTable4};
    return part;
}

const game_production::ScriptApiPart& ScriptPhysicsPart5() {
    static const game_production::ScriptApiPart part{RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION5, &kTable5};
    return part;
}

}  // namespace rm::physics
