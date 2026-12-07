// スクリプトの API の Tween の部分 (sdk/RMTween.h / RMTweenAbi.h)。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/tween/runtime/ScriptTween.h"

#include "rm_engine/tween/runtime/TweenWorld.h"
#include "rm_engine/tween/runtime/sdk/RMTweenAbi.h"

#include <format>
#include <limits>

namespace rm::tween {

namespace {

using game_production::ScriptWorld;

ScriptWorld& World(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }
bool IdOk(uint64_t id) { return id != 0 && id <= static_cast<uint64_t>(std::numeric_limits<int>::max()); }

int StartApi(void* ctx, uint64_t entity, int channel, const float value[4], uint32_t mask, int relative, float seconds, int ease, float delay,
             int loop, int count, double id) {
    ScriptWorld& w = World(ctx);
    if (!w.scene || !IdOk(entity) || !value || channel < 0 || channel >= kChannelCount) return 0;
    TweenRequest r;
    r.entity = static_cast<int>(entity);
    r.channel = static_cast<TweenChannel>(channel);
    r.value = {{value[0], value[1], value[2], value[3]}};
    r.mask = mask & kAllParts;
    r.relative = relative != 0;
    r.timing.seconds = seconds;
    r.timing.ease = EaseCurveOf(ease);
    r.timing.delay = delay;
    r.timing.loop = loop == 1 ? TweenLoop::Repeat : loop == 2 ? TweenLoop::PingPong : TweenLoop::Once;
    r.timing.count = count;
    r.id = id;
    std::string why;
    if (TweenWorldOf(*w.scene).Start(*w.scene, w.registry, r, &why)) return 1;
    w.TellOnce(std::format("tween:{}:{}", entity, channel), "rm::Tween: " + why);
    return 0;
}

int StopApi(void* ctx, uint64_t entity) {
    ScriptWorld& w = World(ctx);
    return w.scene && IdOk(entity) ? static_cast<int>(TweenWorldOf(*w.scene).Stop(static_cast<int>(entity))) : 0;
}

int PlayingApi(void* ctx, uint64_t entity) {
    ScriptWorld& w = World(ctx);
    return w.scene && IdOk(entity) && TweenWorldOf(*w.scene).Playing(static_cast<int>(entity)) ? 1 : 0;
}

int PlayApi(void* ctx, uint64_t entity) {
    ScriptWorld& w = World(ctx);
    return w.scene && IdOk(entity) ? static_cast<int>(TweenWorldOf(*w.scene).PlayMotions(*w.scene, w.registry, static_cast<int>(entity))) : 0;
}

const RmTweenApi kTable{&StartApi, &StopApi, &PlayingApi, &PlayApi};

}  // namespace

const game_production::ScriptApiPart& ScriptTweenPart() {
    static const game_production::ScriptApiPart part{RM_PART_TWEEN, RM_PART_TWEEN_VERSION, &kTable};
    return part;
}

}  // namespace rm::tween
