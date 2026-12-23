// スクリプトの API のタイムラインの部分 (sdk/RMTimeline.h / RMTimelineAbi.h)。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/timeline/runtime/ScriptTimeline.h"

#include "rm_engine/timeline/runtime/TimelineWorld.h"
#include "rm_engine/timeline/runtime/sdk/RMTimelineAbi.h"

#include <format>
#include <limits>

namespace rm::timeline {

namespace {

using game_production::ScriptWorld;

ScriptWorld& World(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }
bool IdOk(uint64_t id) { return id != 0 && id <= static_cast<uint64_t>(std::numeric_limits<int>::max()); }

int CommandApi(void* ctx, uint64_t entity, int command, const char* guid, float seconds) {
    ScriptWorld& w = World(ctx);
    if (!w.scene || !IdOk(entity)) return 0;
    TimelineWorld& tw = TimelineWorldOf(*w.scene);
    const int e = static_cast<int>(entity);
    bool ok = false;
    switch (command) {
        case RM_TIMELINE_PLAY: {
            AssetRef other;
            if (guid) other.guid = guid;
            ok = tw.Play(*w.scene, e, other.Empty() ? nullptr : &other);
            break;
        }
        case RM_TIMELINE_PAUSE: ok = tw.Pause(*w.scene, e); break;
        case RM_TIMELINE_STOP: ok = tw.Stop(*w.scene, e); break;
        case RM_TIMELINE_SEEK: ok = tw.Seek(*w.scene, e, seconds); break;
        case RM_TIMELINE_SKIP: ok = tw.Skip(*w.scene, e); break;
        default: return 0;
    }
    if (!ok) w.TellOnce(std::format("timeline:{}", entity), "rm::Timeline: その物に部品「タイムラインを流す」がありません");
    return ok ? 1 : 0;
}

float QueryApi(void* ctx, uint64_t entity, int what) {
    ScriptWorld& w = World(ctx);
    if (!w.scene || !IdOk(entity)) return 0;
    const TimelineWorld* tw = FindTimelineWorld(*w.scene);
    if (!tw) return 0;
    const int e = static_cast<int>(entity);
    switch (what) {
        case RM_TIMELINE_TIME: return tw->Time(e);
        case RM_TIMELINE_LENGTH: return tw->Length(e);
        case RM_TIMELINE_PLAYING: return tw->Playing(e) ? 1.f : 0.f;
        default: return 0;
    }
}

const RmTimelineApi kTable{&CommandApi, &QueryApi};

}  // namespace

const game_production::ScriptApiPart& ScriptTimelinePart() {
    static const game_production::ScriptApiPart part{RM_PART_TIMELINE, RM_PART_TIMELINE_VERSION, &kTable};
    return part;
}

}  // namespace rm::timeline
