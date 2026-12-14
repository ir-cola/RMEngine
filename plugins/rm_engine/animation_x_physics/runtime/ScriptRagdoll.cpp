// スクリプトの API のラグドールの部分 (sdk/RMRagdoll.h / RMRagdollAbi.h)。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/animation_x_physics/runtime/ScriptRagdoll.h"

#include "rm_engine/animation_x_physics/runtime/Ragdoll.h"
#include "rm_engine/animation_x_physics/runtime/RagdollWorld.h"
#include "rm_engine/animation_x_physics/runtime/sdk/RMRagdollAbi.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string_view>

namespace rm::animation_x_physics {

namespace {

using game_production::Scene;
using game_production::ScriptWorld;

// その物の番号 (使えない: 0)。
int IdOf(uint64_t id) { return id != 0 && id <= static_cast<uint64_t>(std::numeric_limits<int>::max()) ? static_cast<int>(id) : 0; }
Scene* SceneOf(void* ctx) { return static_cast<ScriptWorld*>(ctx)->scene; }

Ragdoll* RagdollOf(void* ctx, uint64_t entity) {
    Scene* s = SceneOf(ctx);
    game_production::SceneEntity* e = s && IdOf(entity) ? s->Find(IdOf(entity)) : nullptr;
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<Ragdoll>().name) : nullptr;
    return c && c->Known() ? static_cast<Ragdoll*>(c->value.Get()) : nullptr;
}

int EnableApi(void* ctx, uint64_t entity, int32_t on, float fade) {
    Scene* s = SceneOf(ctx);
    return s && IdOf(entity) && EnableRagdoll(*s, IdOf(entity), on != 0, std::isfinite(fade) ? fade : -1.f) ? 1 : 0;
}

int ActiveApi(void* ctx, uint64_t entity) {
    Scene* s = SceneOf(ctx);
    return s && IdOf(entity) && RagdollActive(*s, IdOf(entity)) ? 1 : 0;
}

int AddImpulseApi(void* ctx, uint64_t entity, const char* bone, float x, float y, float z) {
    Scene* s = SceneOf(ctx);
    if (!s || !IdOf(entity)) return 0;
    return AddRagdollImpulse(*s, IdOf(entity), bone ? std::string_view(bone) : std::string_view(), {x, y, z}) ? 1 : 0;
}

int SetPoweredApi(void* ctx, uint64_t entity, float strength) {
    Ragdoll* rd = RagdollOf(ctx, entity);
    if (!rd || !std::isfinite(strength)) return 0;
    rd->strength = std::clamp(strength, 0.f, 1.f);
    rd->motion = rd->strength > 0 ? RagdollMotion::Powered : RagdollMotion::Limp;
    return 1;
}

int RestingApi(void* ctx, uint64_t entity) {
    Scene* s = SceneOf(ctx);
    const auto r = s && IdOf(entity) ? RagdollResting(*s, IdOf(entity)) : std::nullopt;
    return r && *r ? 1 : 0;
}

int FaceUpApi(void* ctx, uint64_t entity) {
    Scene* s = SceneOf(ctx);
    const auto r = s && IdOf(entity) ? RagdollFaceUp(*s, IdOf(entity)) : std::nullopt;
    return r && *r ? 1 : 0;
}

int BonePositionApi(void* ctx, uint64_t entity, const char* bone, float* out) {
    Scene* s = SceneOf(ctx);
    const auto p = s && IdOf(entity) && bone ? RagdollBonePosition(*s, IdOf(entity), bone) : std::nullopt;
    if (!p) return 0;
    if (out) out[0] = p->x, out[1] = p->y, out[2] = p->z;
    return 1;
}

constexpr RmRagdollApi kTable{&EnableApi, &ActiveApi, &AddImpulseApi, &SetPoweredApi, &RestingApi, &FaceUpApi, &BonePositionApi};

}  // namespace

const game_production::ScriptApiPart& ScriptRagdollPart() {
    static const game_production::ScriptApiPart part{RM_PART_RAGDOLL, RM_PART_RAGDOLL_VERSION, &kTable};
    return part;
}

}  // namespace rm::animation_x_physics
