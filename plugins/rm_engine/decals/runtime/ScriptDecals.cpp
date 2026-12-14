#include "rm_engine/decals/runtime/ScriptDecals.h"

#include "rm_engine/decals/runtime/Decal.h"
#include "rm_engine/decals/runtime/DecalCut.h"
#include "rm_engine/decals/runtime/sdk/RMDecalsAbi.h"

#include <cmath>
#include <limits>

namespace rm::decals {

namespace {

// 見本の部品「デカール」(最初のもの)。無い: null。
Decal* LookOf(void* ctx, uint64_t id) {
    auto& w = *static_cast<game_production::ScriptWorld*>(ctx);
    if (!w.scene || id == 0 || id > static_cast<uint64_t>(std::numeric_limits<int>::max())) return nullptr;
    game_production::SceneEntity* e = w.scene->Find(static_cast<int>(id));
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<Decal>().name) : nullptr;
    return c && c->Known() ? static_cast<Decal*>(c->value.Get()) : nullptr;
}

bool Finite(const float* v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

int Stamp(void* ctx, uint64_t look, const float at[3], const float normal[3], float spin, float scale) {
    Decal* d = LookOf(ctx, look);
    if (!d || !at || !normal || !Finite(at) || !Finite(normal)) return 0;
    const float s = std::isfinite(scale) && scale > 0 ? scale : 1.f;
    const Vec3 size{d->size.x * s, d->size.y * s, d->size.z * s};
    if (!d->stamps) d->stamps = std::make_shared<DecalStamps>();
    AddStamp(*d->stamps, StampMatrix({at[0], at[1], at[2]}, {normal[0], normal[1], normal[2]}, std::isfinite(spin) ? spin : 0.f, size), d->keep);
    return 1;
}

void Clear(void* ctx, uint64_t look) {
    if (Decal* d = LookOf(ctx, look); d && d->stamps) d->stamps->list.clear();
}

uint32_t Count(void* ctx, uint64_t look) {
    const Decal* d = LookOf(ctx, look);
    return d && d->stamps ? static_cast<uint32_t>(d->stamps->list.size()) : 0;
}

constexpr RmDecalsApi kTable{&Stamp, &Clear, &Count};

}  // namespace

const game_production::ScriptApiPart& ScriptDecalsPart() {
    static const game_production::ScriptApiPart part{RM_PART_DECALS, RM_PART_DECALS_VERSION, &kTable};
    return part;
}

}  // namespace rm::decals
