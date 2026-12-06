// スクリプト API の 2D アニメーション部分 (RMAnim2D.h / RMAnim2DAbi.h): 再生しているシーンのスプライトのアニメーター
// (その欄と、ゲームの間の再生) を直に動かす。進めるのはシステム「スプライトのアニメーター」。RmApi::ctx は ScriptWorld。

#include "rm_engine/game_x_animation2d/runtime/ScriptSpriteAnimator.h"

#include "rm_engine/game_x_animation2d/runtime/SpriteAnimatorRun.h"
#include "rm_engine/game_x_animation2d/runtime/sdk/RMAnim2DAbi.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace rm::game_x_animation2d {

namespace {

struct Found {
    SpriteAnimator* a = nullptr;
    int id = 0;
};

Found Of(void* ctx, uint64_t id) {
    auto& w = *static_cast<game_production::ScriptWorld*>(ctx);
    if (!w.scene || id == 0 || id > static_cast<uint64_t>(std::numeric_limits<int>::max())) return {};
    game_production::SceneEntity* e = w.scene->Find(static_cast<int>(id));
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<SpriteAnimator>().name) : nullptr;
    if (!c || !c->Known()) return {};
    return {static_cast<SpriteAnimator*>(c->value.Get()), static_cast<int>(id)};
}

uint32_t Copy(std::string_view s, char* buf, uint32_t cap) {
    if (buf && cap > 0) std::memcpy(buf, s.data(), std::min<size_t>(s.size(), cap));
    return static_cast<uint32_t>(s.size());
}

int Has(void* ctx, uint64_t id) { return Of(ctx, id).a ? 1 : 0; }
int Play(void* ctx, uint64_t id, const char* clip) {
    const Found f = Of(ctx, id);
    return f.a && PlayClip(RunOf(*f.a, f.id), *f.a, clip ? clip : "") ? 1 : 0;
}
int HasClip(void* ctx, uint64_t id, const char* clip) {
    const Found f = Of(ctx, id);
    return f.a && f.a->run && f.a->run->set && space2d::FindFrameClip(*f.a->run->set, clip ? clip : "") >= 0 ? 1 : 0;
}
uint32_t ClipName(void* ctx, uint64_t id, char* buf, uint32_t cap) {
    const Found f = Of(ctx, id);
    return f.a ? Copy(f.a->clip, buf, cap) : 0;
}
void SetPaused(void* ctx, uint64_t id, int paused) {
    const Found f = Of(ctx, id);
    if (!f.a) return;
    SpriteAnimatorRun& run = RunOf(*f.a, f.id);
    run.paused = paused != 0;
    if (!run.paused) run.asked = true;
}
int Paused(void* ctx, uint64_t id) {
    const Found f = Of(ctx, id);
    return f.a && f.a->run && f.a->run->paused ? 1 : 0;
}
float Speed(void* ctx, uint64_t id) {
    const Found f = Of(ctx, id);
    return f.a ? f.a->speed : 0.f;
}
void SetSpeed(void* ctx, uint64_t id, float speed) {
    const Found f = Of(ctx, id);
    if (f.a && std::isfinite(speed)) f.a->speed = std::clamp(speed, -10.f, 10.f);
}
int Loop(void* ctx, uint64_t id) {
    const Found f = Of(ctx, id);
    return f.a && f.a->loop ? 1 : 0;
}
void SetLoop(void* ctx, uint64_t id, int loop) {
    const Found f = Of(ctx, id);
    if (f.a) f.a->loop = loop != 0;
}
float TimeOf(void* ctx, uint64_t id) {
    const Found f = Of(ctx, id);
    return f.a && f.a->run ? Time(*f.a->run, *f.a) : 0.f;
}
void SetTimeOf(void* ctx, uint64_t id, float seconds) {
    const Found f = Of(ctx, id);
    if (f.a) SetTime(RunOf(*f.a, f.id), seconds);
}
float DurationOf(void* ctx, uint64_t id) {
    const Found f = Of(ctx, id);
    return f.a && f.a->run ? Duration(*f.a->run) : 0.f;
}
int EndedOf(void* ctx, uint64_t id) {
    const Found f = Of(ctx, id);
    return f.a && f.a->run && Ended(*f.a->run, *f.a) ? 1 : 0;
}
int Frame(void* ctx, uint64_t id) {
    const Found f = Of(ctx, id);
    return f.a && f.a->run ? CurrentCell(*f.a->run, *f.a) : -1;
}
int SetParam(void* ctx, uint64_t id, const char* name, float value, int trigger) {
    const Found f = Of(ctx, id);
    if (!f.a || !name || !std::isfinite(value)) return 0;
    return animation::SetRunParam(RunOf(*f.a, f.id), name, value, trigger != 0) ? 1 : 0;
}
float Param(void* ctx, uint64_t id, const char* name) {
    const Found f = Of(ctx, id);
    return f.a && f.a->run && name ? animation::RunParam(*f.a->run, name) : 0.f;
}
uint32_t State(void* ctx, uint64_t id, char* buf, uint32_t cap) {
    const Found f = Of(ctx, id);
    return f.a && f.a->run ? Copy(animation::RunStateName(*f.a->run), buf, cap) : 0;
}
float StateTime(void* ctx, uint64_t id) {
    const Found f = Of(ctx, id);
    return f.a && f.a->run ? StateFraction(*f.a->run, *f.a) : 0.f;
}
int PlayStateOf(void* ctx, uint64_t id, const char* state) {
    const Found f = Of(ctx, id);
    return f.a && state && PlayState(RunOf(*f.a, f.id), *f.a, state) ? 1 : 0;
}

const RmSpriteAnimatorApi kTable{Has,       Play,     HasClip,  ClipName, SetPaused, Paused,     Speed,   SetSpeed, Loop,      SetLoop,
                                 TimeOf,    SetTimeOf, DurationOf, EndedOf, Frame,     SetParam,   Param,   State,    StateTime, PlayStateOf};

}  // namespace

const game_production::ScriptApiPart& ScriptSpriteAnimatorPart() {
    static const game_production::ScriptApiPart part{RM_PART_SPRITE_ANIMATOR, RM_PART_SPRITE_ANIMATOR_VERSION, &kTable};
    return part;
}

}  // namespace rm::game_x_animation2d
