// スクリプトの API の「斬る」の部分 (sdk/RMSlice.h / RMSliceAbi.h)。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/game_x_mesh_edit/runtime/ScriptSlice.h"

#include "rm_engine/game_x_mesh_edit/runtime/SliceScene.h"
#include "rm_engine/game_x_mesh_edit/runtime/Sliceable.h"
#include "rm_engine/game_x_mesh_edit/runtime/sdk/RMSliceAbi.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rm::game_x_mesh_edit {

namespace {

using game_production::ScriptWorld;

bool IdOk(uint64_t id) { return id != 0 && id <= static_cast<uint64_t>(std::numeric_limits<int>::max()); }
float Clean(float v, float lo, float hi, float fallback) { return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback; }
Vec3 Vec(const float* p) { return {p[0], p[1], p[2]}; }

WorldBlade BladeOf(const RmSliceBlade& raw) {
    mesh_edit::BladeParams p;
    p.shape = raw.shape >= 0 && raw.shape <= 3 ? static_cast<mesh_edit::BladeShape>(raw.shape) : mesh_edit::BladeShape::Straight;
    p.length = Clean(raw.length, 0.01f, 10000, 1);
    p.bendAngle = Clean(raw.bendAngle, -80, 80, 45);
    p.bendAt = Clean(raw.bendAt, 0, 1, 0.5f);
    p.height = Clean(raw.height, 0, 5000, 0.1f);
    p.waves = std::clamp(raw.waves, 1, 32);
    p.segments = std::clamp(raw.segments, 2, 64);
    WorldBlade b;
    b.blade.origin = Vec(raw.origin);
    b.blade.across = Vec(raw.across);
    b.blade.normal = Vec(raw.normal);
    b.blade.line = mesh_edit::BladeLine(p);
    b.reach = Clean(raw.width, 0, 1e9f, 0) * 0.5f;
    b.depth = Clean(raw.depth, 0, 1e9f, 0) * 0.5f;
    return b;
}

int32_t Write(const std::vector<SplitResult>& cut, uint64_t* pieces, int32_t maxPieces) {
    if (pieces) {
        int32_t at = 0;
        for (const SplitResult& r : cut) {
            if (at + 2 > maxPieces) break;
            pieces[at++] = static_cast<uint64_t>(r.front);
            pieces[at++] = static_cast<uint64_t>(r.back);
        }
    }
    return static_cast<int32_t>(cut.size());
}

int CutApi(void* ctx, uint64_t entity, const RmSliceBlade* blade, uint64_t* front, uint64_t* back) {
    if (front) *front = 0;
    if (back) *back = 0;
    ScriptWorld* w = static_cast<ScriptWorld*>(ctx);
    if (!w->scene || !IdOk(entity) || !blade) return 0;
    const SplitResult r = CutInPlay(*w->scene, w, static_cast<int>(entity), BladeOf(*blade));
    if (r.front == 0) return 0;
    if (front) *front = static_cast<uint64_t>(r.front);
    if (back) *back = static_cast<uint64_t>(r.back);
    return 1;
}

int32_t CutAllApi(void* ctx, const RmSliceBlade* blade, uint64_t* pieces, int32_t maxPieces) {
    ScriptWorld* w = static_cast<ScriptWorld*>(ctx);
    if (!w->scene || !blade) return 0;
    std::vector<SplitResult> cut;
    CutAllInPlay(*w->scene, w, BladeOf(*blade), 0, &cut);
    return Write(cut, pieces, maxPieces);
}

int32_t CutWithApi(void* ctx, uint64_t bladeEntity, uint64_t* pieces, int32_t maxPieces) {
    ScriptWorld* w = static_cast<ScriptWorld*>(ctx);
    if (!w->scene || !IdOk(bladeEntity)) return 0;
    game_production::SceneEntity* e = w->scene->Find(static_cast<int>(bladeEntity));
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<SliceBlade>().name) : nullptr;
    if (!c || !c->Known()) return 0;
    const SliceBlade blade = *static_cast<const SliceBlade*>(c->value.Get());
    const int target = IdOk(blade.target.id) ? static_cast<int>(blade.target.id) : 0;
    std::vector<SplitResult> cut;
    CutAllInPlay(*w->scene, w, BladeOfEntity(*w->scene, static_cast<int>(bladeEntity), blade), target, &cut);
    return Write(cut, pieces, maxPieces);
}

int32_t CutsApi(void* ctx, uint64_t entity) {
    ScriptWorld* w = static_cast<ScriptWorld*>(ctx);
    if (!w->scene || !IdOk(entity)) return -1;
    game_production::SceneEntity* e = w->scene->Find(static_cast<int>(entity));
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<Sliceable>().name) : nullptr;
    return c && c->Known() ? static_cast<const Sliceable*>(c->value.Get())->cuts : -1;
}

constexpr RmSliceApi kTable{&CutApi, &CutAllApi, &CutWithApi, &CutsApi};

}  // namespace

const game_production::ScriptApiPart& ScriptSlicePart() {
    static const game_production::ScriptApiPart part{RM_PART_SLICE, RM_PART_SLICE_VERSION, &kTable};
    return part;
}

}  // namespace rm::game_x_mesh_edit
