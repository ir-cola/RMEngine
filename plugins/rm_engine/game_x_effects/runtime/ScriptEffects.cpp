// スクリプトの API のエフェクトの部分 (sdk/RMEffects.h / RMEffectsAbi.h)。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/game_x_effects/runtime/ScriptEffects.h"

#include "rm_engine/game_x_effects/runtime/EffectWorld.h"
#include "rm_engine/game_x_effects/runtime/sdk/RMEffectsAbi.h"

#include <format>
#include <limits>

namespace rm::game_x_effects {

namespace {

using game_production::ScriptWorld;

ScriptWorld& World(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }
bool IdOk(uint64_t id) { return id != 0 && id <= static_cast<uint64_t>(std::numeric_limits<int>::max()); }

int CommandApi(void* ctx, uint64_t entity, int command) {
    ScriptWorld& w = World(ctx);
    if (!w.scene || !IdOk(entity)) return 0;
    EffectWorld& ew = EffectWorldOf(*w.scene);
    const int e = static_cast<int>(entity);
    bool ok = false;
    switch (command) {
        case RM_EFFECTS_PLAY: ok = ew.Play(*w.scene, e); break;
        case RM_EFFECTS_STOP: ok = ew.Stop(*w.scene, e); break;
        default: return 0;
    }
    if (!ok) w.TellOnce(std::format("effects:{}", entity), "rm::Effects: その物に部品「エフェクト」がありません");
    return ok ? 1 : 0;
}

float QueryApi(void* ctx, uint64_t entity, int what) {
    ScriptWorld& w = World(ctx);
    if (!w.scene || !IdOk(entity)) return 0;
    const EffectWorld* ew = FindEffectWorld(*w.scene);
    const EffectPlayback* p = ew ? ew->Find(static_cast<int>(entity)) : nullptr;
    if (!p) return 0;
    switch (what) {
        case RM_EFFECTS_PLAYING: return p->playing ? 1.f : 0.f;
        case RM_EFFECTS_TIME: return p->time;
        default: return 0;
    }
}

uint64_t SpawnApi(void* ctx, const char* guid, float px, float py, float pz, float ux, float uy, float uz, uint64_t parent) {
    ScriptWorld& w = World(ctx);
    if (!w.scene) return 0;
    AssetRef ref;
    if (guid) ref.guid = guid;
    if (ref.Empty()) {
        w.TellOnce("effects:spawn-empty", "rm::Effects::Spawn: エフェクトが空です (アセットのパネルから .rmeffect を欄にドラッグします)");
        return 0;
    }
    const int under = IdOk(parent) ? static_cast<int>(parent) : 0;
    const int id = EffectWorldOf(*w.scene).Spawn(*w.scene, ref, Vec3{px, py, pz}, Vec3{ux, uy, uz}, under);
    return id > 0 ? static_cast<uint64_t>(id) : 0;
}

const RmEffectsApi kTable{&CommandApi, &QueryApi, &SpawnApi};

}  // namespace

const game_production::ScriptApiPart& ScriptEffectsPart() {
    static const game_production::ScriptApiPart part{RM_PART_EFFECTS, RM_PART_EFFECTS_VERSION, &kTable};
    return part;
}

}  // namespace rm::game_x_effects
