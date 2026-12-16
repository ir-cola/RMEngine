// 物の見た目と、デバッグの文字 (RmAbi.h の RmObjectApi / RmDebugTextApi)。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/game_production/runtime/ScriptLook.h"

#include "rm_engine/game_production/runtime/DebugDraw.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <string>

namespace rm::game_production {

namespace {

float Unit(float v) { return std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 1.f; }

ScriptWorld* WorldOf(void* ctx) { return static_cast<ScriptWorld*>(ctx); }

bool EntityId(const ScriptWorld* w, RmEntityId e, int& id) {
    if (!w || !w->scene || e == 0 || e > static_cast<RmEntityId>(std::numeric_limits<int>::max())) return false;
    id = static_cast<int>(e);
    return w->scene->Find(id) != nullptr;
}

int ApiColor(void* ctx, RmEntityId e, float out[4]) {
    const ScriptWorld* w = WorldOf(ctx);
    int id = 0;
    Color c;
    if (!EntityId(w, e, id) || !ReadObjectColor(w->registry, *w->scene, id, c)) return 0;
    out[0] = c.r, out[1] = c.g, out[2] = c.b, out[3] = c.a;
    return 1;
}

int ApiSetColor(void* ctx, RmEntityId e, const float color[4]) {
    ScriptWorld* w = WorldOf(ctx);
    int id = 0;
    if (!EntityId(w, e, id)) return 0;
    return WriteObjectColor(w->registry, *w->scene, id, {color[0], color[1], color[2], color[3]}) ? 1 : 0;
}

constexpr RmObjectApi kObject{&ApiColor, &ApiSetColor};

void ApiText(void* ctx, int32_t where, const float at[3], const char* utf8, const float color[4], float size, float seconds) {
    ScriptWorld* w = WorldOf(ctx);
    if (!w || !w->debug || !utf8 || !*utf8) return;  // (書き出したゲーム: 置き場が無い)
    const DebugSpace space = where == RM_DEBUG_TEXT_3D ? DebugSpace::Space3D : where == RM_DEBUG_TEXT_2D ? DebugSpace::Space2D : DebugSpace::Screen;
    const Vec3 p{at[0], at[1], space == DebugSpace::Space3D ? at[2] : 0.f};
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return;
    if (!w->debug->AddText(space, p, utf8, {color[0], color[1], color[2], color[3]}, size, seconds) && w->debug->TakeOverflowNotice() && w->log) {
        w->log(1, std::format("デバッグ描画の文字が多すぎます ({} 個まで)。それより多い分は描きません", DebugDraw::kMaxTexts));
    }
}

constexpr RmDebugTextApi kDebugText{&ApiText};

}  // namespace

bool ReadObjectColor(const RuntimeRegistry* registry, const Scene& scene, int entity, Color& out) {
    if (!registry) return false;
    for (const auto& c : registry->Contributions<ObjectColorInfo>(kObjectColorPoint)) {
        if (c.item->read && c.item->read(scene, entity, out)) return true;
    }
    return false;
}

bool WriteObjectColor(const RuntimeRegistry* registry, Scene& scene, int entity, Color color) {
    if (!registry) return false;
    const Color shown{Unit(color.r), Unit(color.g), Unit(color.b), Unit(color.a)};
    for (const auto& c : registry->Contributions<ObjectColorInfo>(kObjectColorPoint)) {
        if (c.item->write && c.item->write(scene, entity, shown)) return true;
    }
    return false;
}

const void* ScriptObjectTable() { return &kObject; }
const void* ScriptDebugTextTable() { return &kDebugText; }

}  // namespace rm::game_production
