// スクリプト API の物理の部分 (sdk/RMPhysics.h / RMPhysicsAbi.h): 力、速さ、レイ、キャラクター、関節、下に降りる、回る・重なり・眠る・重力・MoveTo・材質つきのレイ。再生しているシーンに対して働く。
// RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/physics/runtime/ScriptPhysics.h"

#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/physics/runtime/CollisionLayers.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Joint.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/physics/runtime/sdk/RMPhysicsAbi.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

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

int SphereCastLayersApi(void* ctx, const float o[3], const float d[3], float radius, float maxDistance, uint64_t ignore, uint32_t layers, RmRayHit* hit) {
    game_production::Scene* s = SceneOf(ctx);
    if (!s) return 0;
    const auto h = WorldOf(*s).SphereCast({o[0], o[1], o[2]}, {d[0], d[1], d[2]}, radius, maxDistance, IgnoreOf(ignore), layers);
    if (!h) return 0;
    WriteHit(*h, hit);
    return 1;
}

int SphereCastApi(void* ctx, const float o[3], const float d[3], float radius, float maxDistance, uint64_t ignore, RmRayHit* hit) {
    return SphereCastLayersApi(ctx, o, d, radius, maxDistance, ignore, kAllLayers, hit);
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

// 版 5: 回る・重なり・眠る・重力・壁の手前で止まる移動。
void Write3(Vec3 v, float out[3]) { out[0] = v.x, out[1] = v.y, out[2] = v.z; }

int AddTorqueApi(void* ctx, uint64_t e, const float t[3], int impulse) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).AddTorque(*s, static_cast<int>(e), {t[0], t[1], t[2]}, impulse != 0) ? 1 : 0;
}

int AddForceAtPointApi(void* ctx, uint64_t e, const float f[3], const float p[3], int impulse) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).AddForceAtPoint(*s, static_cast<int>(e), {f[0], f[1], f[2]}, {p[0], p[1], p[2]}, impulse != 0) ? 1 : 0;
}

int GetAngularVelocityApi(void* ctx, uint64_t e, float out[3]) {
    Write3({0, 0, 0}, out);
    game_production::Scene* s = SceneOf(ctx);
    const auto v = s && IdOk(e) ? WorldOf(*s).AngularVelocity(*s, static_cast<int>(e)) : std::nullopt;
    if (!v) return 0;
    Write3(*v, out);
    return 1;
}

int SetAngularVelocityApi(void* ctx, uint64_t e, const float v[3]) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).SetAngularVelocity(*s, static_cast<int>(e), {v[0], v[1], v[2]}) ? 1 : 0;
}

int IsSleepingApi(void* ctx, uint64_t e) {
    game_production::Scene* s = SceneOf(ctx);
    const PhysicsWorld* w = s ? FindWorldOf(*s) : nullptr;  // (眠っているかを聞くだけで世界を作らない)
    return w && IdOk(e) && w->Sleeping(static_cast<int>(e)).value_or(false) ? 1 : 0;
}

int WakeUpApi(void* ctx, uint64_t e) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).WakeUp(*s, static_cast<int>(e)) ? 1 : 0;
}

int GetGravityApi(void* ctx, float out[3]) {
    game_production::Scene* s = SceneOf(ctx);
    const PhysicsSettings* settings = s ? s->Setting<PhysicsSettings>() : nullptr;
    Write3(settings ? settings->gravity : PhysicsSettings{}.gravity, out);
    return settings ? 1 : 0;
}

int SetGravityApi(void* ctx, const float g[3]) {
    game_production::Scene* s = SceneOf(ctx);
    PhysicsSettings* settings = s ? s->Setting<PhysicsSettings>() : nullptr;
    if (!settings || !std::isfinite(g[0]) || !std::isfinite(g[1]) || !std::isfinite(g[2])) return 0;
    settings->gravity = {g[0], g[1], g[2]};  // (Play のコピーのシーン: ■ で元に戻る。次のステップから効く)
    return 1;
}

int OverlapSphereLayersApi(void* ctx, const float c[3], float radius, uint64_t ignore, int triggers, uint32_t layers, uint64_t* out, int max) {
    game_production::Scene* s = SceneOf(ctx);
    if (!s) return 0;
    const std::vector<int> found = WorldOf(*s).OverlapSphere({c[0], c[1], c[2]}, radius, IgnoreOf(ignore), triggers != 0, layers);
    for (int i = 0; out && i < max && i < static_cast<int>(found.size()); ++i) out[i] = static_cast<uint64_t>(std::max(found[static_cast<size_t>(i)], 0));
    return static_cast<int>(found.size());
}

int OverlapSphereApi(void* ctx, const float c[3], float radius, uint64_t ignore, int triggers, uint64_t* out, int max) {
    return OverlapSphereLayersApi(ctx, c, radius, ignore, triggers, kAllLayers, out, max);
}

int MoveToApi(void* ctx, uint64_t e, const float p[3], RmRayHit* hit) {
    game_production::Scene* s = SceneOf(ctx);
    if (!s || !IdOk(e)) return 0;
    const PhysicsWorld::MoveResult r = WorldOf(*s).MoveTo(*s, static_cast<int>(e), {p[0], p[1], p[2]});
    if (!r.moved) return 0;
    if (!r.hit) return 1;
    WriteHit(*r.hit, hit);
    return 2;
}

constexpr RmPhysicsApi5 kTable5{kTable4,           &AddTorqueApi,  &AddForceAtPointApi, &GetAngularVelocityApi, &SetAngularVelocityApi, &IsSleepingApi,
                                &WakeUpApi,        &GetGravityApi, &SetGravityApi,      &OverlapSphereApi,      &MoveToApi};

// 版 6: キャラクターの大きさと縦の速さ (簡易移動 (2D 横から))。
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

constexpr RmPhysicsApi6 kTable6{kTable5, &CharacterSizeApi, &SetVerticalSpeedApi};

// 版 7: 重力の場 (docs/GRAVITY.md)。
int GravityAtApi(void* ctx, const float p[3], float out[3], uint64_t* field) {
    game_production::Scene* s = SceneOf(ctx);
    if (field) *field = 0;
    if (!s) {
        Write3(PhysicsSettings{}.gravity, out);
        return RM_GRAVITY_FROM_SCENE;
    }
    const GravitySample g = WorldOf(*s).GravityAt(*s, {p[0], p[1], p[2]});
    Write3(g.gravity, out);
    if (field) *field = static_cast<uint64_t>(std::max(g.entity, 0));
    return static_cast<int>(g.from);  // (GravityFrom と RM_GRAVITY_FROM_* は同じ並び)
}

int CharacterUpApi(void* ctx, uint64_t e, float out[3]) {
    Write3({0, 1, 0}, out);
    game_production::Scene* s = SceneOf(ctx);
    if (!s || !IdOk(e)) return 0;
    PhysicsWorld& w = WorldOf(*s);
    if (!w.CharacterGravity(*s, static_cast<int>(e))) return 0;  // (まだ体の無いキャラクター: ここで作る)
    const auto up = w.CharacterUp(static_cast<int>(e));
    if (!up) return 0;
    Write3(*up, out);
    return 1;
}

int SetGravityFieldEnabledApi(void* ctx, uint64_t e, int enabled) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && WorldOf(*s).SetGravityFieldEnabled(*s, static_cast<int>(e), enabled != 0) ? 1 : 0;
}

int GravityFieldEnabledApi(void* ctx, uint64_t e) {
    const game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) && PhysicsWorld::GravityFieldEnabled(*s, static_cast<int>(e)).value_or(false) ? 1 : 0;
}

static_assert(static_cast<int>(GravityFrom::Outward) == RM_GRAVITY_FROM_OUTWARD && static_cast<int>(GravityFrom::Point) == RM_GRAVITY_FROM_POINT);
constexpr RmPhysicsApi7 kTable7{kTable6, &GravityAtApi, &CharacterUpApi, &SetGravityFieldEnabledApi, &GravityFieldEnabledApi};

// 版 8: 材質つきのレイ。
int RaycastLayersApi(void* ctx, const float o[3], const float d[3], float maxDistance, uint64_t ignore, uint32_t layers, RmRayHit* hit, int32_t* material,
                     char* name, uint32_t capacity, uint32_t* nameLength) {
    game_production::Scene* s = SceneOf(ctx);
    if (!s) return 0;
    const auto h = WorldOf(*s).Raycast({o[0], o[1], o[2]}, {d[0], d[1], d[2]}, maxDistance, IgnoreOf(ignore), layers);
    if (!h) return 0;
    WriteHit(*h, hit);
    if (material) *material = h->material;
    if (nameLength) *nameLength = static_cast<uint32_t>(h->materialName.size());
    if (name && capacity > 0) {
        const size_t n = std::min<size_t>(h->materialName.size(), capacity - 1);
        std::memcpy(name, h->materialName.data(), n);
        name[n] = '\0';
    }
    return 1;
}

int RaycastMaterialApi(void* ctx, const float o[3], const float d[3], float maxDistance, uint64_t ignore, RmRayHit* hit, int32_t* material, char* name,
                       uint32_t capacity, uint32_t* nameLength) {
    return RaycastLayersApi(ctx, o, d, maxDistance, ignore, kAllLayers, hit, material, name, capacity, nameLength);
}

constexpr RmPhysicsApi8 kTable8{kTable7, &RaycastMaterialApi};

// 版 9: 2D の重力の場。
int GravityAt2DApi(void* ctx, const float p[2], float out[2], uint64_t* field) {
    game_production::Scene* s = SceneOf(ctx);
    if (field) *field = 0;
    const GravitySample g = s ? WorldOf(*s).GravityAt(*s, {p[0], p[1], 0}, true) : GravitySample{PhysicsSettings{}.gravity};
    out[0] = g.gravity.x, out[1] = g.gravity.y;
    if (field) *field = static_cast<uint64_t>(std::max(g.entity, 0));
    return static_cast<int>(g.from);
}

constexpr RmPhysicsApi9 kTable9{kTable8, &GravityAt2DApi};

// 版 10: 当たるレイヤーを選ぶ (CollisionLayers.h)。
uint32_t LayerMaskApi(void* ctx, const char* name) {
    auto& w = *static_cast<game_production::ScriptWorld*>(ctx);
    static const std::vector<std::string> kNone;
    const std::string_view layer = name ? name : "";
    const int n = game_production::LayerNumber(w.layers ? *w.layers : kNone, layer);
    if (n >= 0 && n < kMaxLayers) return 1u << n;
    if (w.told.insert(std::format("physics.layer.{}", layer)).second && w.log) {
        w.log(1, n < 0 ? std::format("rm::Physics::Mask: レイヤー「{}」はゲームの設定の「レイヤー」にありません (この名前は使いません)", layer)
                       : std::format("rm::Physics::Mask: レイヤー「{}」は 32 番目より後なので、当たりに使えません", layer));
    }
    return 0;
}

uint32_t LayersHitByApi(void* ctx, uint64_t e) {
    game_production::Scene* s = SceneOf(ctx);
    return s && IdOk(e) ? WorldOf(*s).LayersHitBy(*s, static_cast<int>(e)) : kAllLayers;
}

constexpr RmPhysicsApi10 kTable10{kTable9, &LayerMaskApi, &LayersHitByApi, &RaycastLayersApi, &SphereCastLayersApi, &OverlapSphereLayersApi};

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

const game_production::ScriptApiPart& ScriptPhysicsPart6() {
    static const game_production::ScriptApiPart part{RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION6, &kTable6};
    return part;
}

const game_production::ScriptApiPart& ScriptPhysicsPart7() {
    static const game_production::ScriptApiPart part{RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION7, &kTable7};
    return part;
}

const game_production::ScriptApiPart& ScriptPhysicsPart8() {
    static const game_production::ScriptApiPart part{RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION8, &kTable8};
    return part;
}

const game_production::ScriptApiPart& ScriptPhysicsPart9() {
    static const game_production::ScriptApiPart part{RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION9, &kTable9};
    return part;
}

const game_production::ScriptApiPart& ScriptPhysicsPart10() {
    static const game_production::ScriptApiPart part{RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION10, &kTable10};
    return part;
}

}  // namespace rm::physics
