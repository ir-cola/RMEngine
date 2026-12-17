// スクリプト API のゲームの AI の部分 (sdk/RMAI.h)。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/game_ai/runtime/ScriptAi.h"

#include "rm_engine/game_ai/runtime/AiWorld.h"
#include "rm_engine/game_ai/runtime/sdk/RMAIAbi.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace rm::game_ai {

namespace {

using game_production::Scene;

Scene* SceneOf(void* ctx) { return static_cast<game_production::ScriptWorld*>(ctx)->scene; }
bool IdOk(uint64_t id) { return id != 0 && id <= static_cast<uint64_t>(std::numeric_limits<int>::max()); }

// AI の黒板 (無い: null)。
AiWorld::Agent* AgentOf(void* ctx, uint64_t e) {
    Scene* s = SceneOf(ctx);
    AiWorld* w = s && IdOk(e) ? FindAiWorld(*s) : nullptr;
    return w ? w->Find(static_cast<int>(e)) : nullptr;
}

void MakeNoiseApi(void* ctx, const float at[3], float loudness, uint64_t maker) {
    Scene* s = SceneOf(ctx);
    if (!s || !at) return;
    AiWorldOf(*s).MakeNoise({at[0], at[1], at[2]}, loudness, IdOk(maker) ? static_cast<int>(maker) : 0);
}
int CanSeeApi(void* ctx, uint64_t e) {
    const AiWorld::Agent* a = AgentOf(ctx, e);
    return a && a->board.seen ? 1 : 0;
}
int IsAwareApi(void* ctx, uint64_t e) {
    const AiWorld::Agent* a = AgentOf(ctx, e);
    return a && a->board.aware ? 1 : 0;
}
uint64_t TargetApi(void* ctx, uint64_t e) {
    const AiWorld::Agent* a = AgentOf(ctx, e);
    return a ? static_cast<uint64_t>(a->board.target) : 0;
}
int LastKnownApi(void* ctx, uint64_t e, float out[3]) {
    const AiWorld::Agent* a = AgentOf(ctx, e);
    if (!a || !a->board.aware || !out) return 0;
    out[0] = a->board.known.x, out[1] = a->board.known.y, out[2] = a->board.known.z;
    return 1;
}
int ValueApi(void* ctx, uint64_t e, const char* name, float* out) {
    const AiWorld::Agent* a = AgentOf(ctx, e);
    if (!a || !name) return 0;
    const auto v = BoardValue(a->board, a->eye.position, name);
    if (!v) return 0;
    if (out) *out = static_cast<float>(*v);
    return 1;
}
int SetValueApi(void* ctx, uint64_t e, const char* name, float value) {
    AiWorld::Agent* a = AgentOf(ctx, e);
    if (!a || !name || !*name || IsBuiltinName(name)) return 0;
    if (float* v = FindValue(a->board, name)) {
        *v = value;
    } else {
        a->board.values.emplace_back(name, value);
    }
    return 1;
}

int StateApi(void* ctx, uint64_t e, char* out, int cap) {
    const AiWorld::Agent* a = AgentOf(ctx, e);
    if (!a || !a->rules || a->board.state < 0 || static_cast<size_t>(a->board.state) >= a->rules->states.size()) return 0;
    const std::string& name = a->rules->states[static_cast<size_t>(a->board.state)].name;
    if (out && cap > 0) {
        const size_t n = std::min(name.size(), static_cast<size_t>(cap - 1));
        std::memcpy(out, name.data(), n);
        out[n] = 0;
    }
    return static_cast<int>(name.size());
}
int SetStateApi(void* ctx, uint64_t e, const char* name) {
    Scene* s = SceneOf(ctx);
    AiWorld* w = s && IdOk(e) ? FindAiWorld(*s) : nullptr;
    return w && name && w->SetState(static_cast<int>(e), name) ? 1 : 0;
}

constexpr RmAiApi kTable{&MakeNoiseApi, &CanSeeApi, &IsAwareApi, &TargetApi, &LastKnownApi, &ValueApi, &SetValueApi};
int AlertApi(void* ctx, uint64_t self, uint64_t target, const float at[3]) {
    Scene* s = SceneOf(ctx);
    AiWorld* w = s && IdOk(self) && at ? FindAiWorld(*s) : nullptr;
    return w && w->Alert(static_cast<int>(self), IdOk(target) ? static_cast<int>(target) : 0, {at[0], at[1], at[2]}) ? 1 : 0;
}

constexpr RmAiApi2 kTable2{kTable, &StateApi, &SetStateApi};
constexpr RmAiApi3 kTable3{kTable2, &AlertApi};

}  // namespace

const game_production::ScriptApiPart& ScriptAiPart() {
    static const game_production::ScriptApiPart part{RM_PART_AI, RM_PART_AI_VERSION3, &kTable3};
    return part;
}

}  // namespace rm::game_ai
