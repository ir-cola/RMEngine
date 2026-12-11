// スクリプトの API の道の部分 (sdk/RMPath.h / RMPathAbi.h)。RmApi::ctx はゲーム制作の ScriptWorld。

#include "rm_engine/paths/runtime/ScriptPath.h"

#include "rm_engine/paths/runtime/PathWorld.h"
#include "rm_engine/paths/runtime/sdk/RMPathAbi.h"

#include <cmath>
#include <format>
#include <limits>

namespace rm::path {

namespace {

using game_production::ScriptWorld;

ScriptWorld& World(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }
bool IdOk(uint64_t id) { return id != 0 && id <= static_cast<uint64_t>(std::numeric_limits<int>::max()); }

// その物の「道に沿って動く」(始めていなければ始める)。使えないときはコンソールに 1 回。
PathFollower* Follower(void* ctx, uint64_t entity, const PathLine** line = nullptr) {
    ScriptWorld& w = World(ctx);
    if (!w.scene || !IdOk(entity)) return nullptr;
    std::string why;
    PathFollower* f = PathWorldOf(*w.scene).Prepare(*w.scene, w.registry, static_cast<int>(entity), line, &why);
    if (!f) w.TellOnce(std::format("path:{}", entity), "rm::Path: " + why);
    return f;
}

int PlayApi(void* ctx, uint64_t entity) {
    ScriptWorld& w = World(ctx);
    if (!w.scene || !IdOk(entity)) return 0;
    std::string why;
    if (PathWorldOf(*w.scene).Play(*w.scene, w.registry, static_cast<int>(entity), &why)) return 1;
    w.TellOnce(std::format("path:{}", entity), "rm::Path: " + why);
    return 0;
}

int StopApi(void* ctx, uint64_t entity) {
    PathFollower* f = Follower(ctx, entity);
    if (!f) return 0;
    f->playing = false;
    return 1;
}

int PlayingApi(void* ctx, uint64_t entity) {
    const PathFollower* f = Follower(ctx, entity);
    return f && f->playing ? 1 : 0;
}

int SetSpeedApi(void* ctx, uint64_t entity, float speed) {
    PathFollower* f = Follower(ctx, entity);
    if (!f || !std::isfinite(speed)) return 0;
    f->speed = speed;
    return 1;
}

float SpeedApi(void* ctx, uint64_t entity) {
    const PathFollower* f = Follower(ctx, entity);
    return f ? f->speed : 0.f;
}

int SetDistanceApi(void* ctx, uint64_t entity, float distance) {
    ScriptWorld& w = World(ctx);
    if (!w.scene || !IdOk(entity) || !std::isfinite(distance)) return 0;
    std::string why;
    if (PathWorldOf(*w.scene).SetDistance(*w.scene, w.registry, static_cast<int>(entity), distance, &why)) return 1;
    w.TellOnce(std::format("path:{}", entity), "rm::Path: " + why);
    return 0;
}

float DistanceApi(void* ctx, uint64_t entity) {
    const PathLine* line = nullptr;
    const PathFollower* f = Follower(ctx, entity, &line);
    return f ? WrapDistance(*line, f->distance) : 0.f;
}

int SetProgressApi(void* ctx, uint64_t entity, float progress) {
    const PathLine* line = nullptr;
    if (!Follower(ctx, entity, &line) || !std::isfinite(progress)) return 0;
    return SetDistanceApi(ctx, entity, progress * line->length);
}

float ProgressApi(void* ctx, uint64_t entity) {
    const PathLine* line = nullptr;
    const PathFollower* f = Follower(ctx, entity, &line);
    return f ? WrapDistance(*line, f->distance) / line->length : 0.f;
}

float LengthApi(void* ctx, uint64_t path) {
    ScriptWorld& w = World(ctx);
    if (!w.scene || !IdOk(path)) return 0.f;
    std::string why;
    const auto r = PathWorldOf(*w.scene).ResolvePath(*w.scene, w.registry, static_cast<int>(path), &why);
    if (!r) {
        w.TellOnce(std::format("path:length:{}", path), "rm::Path::Length: " + why);
        return 0.f;
    }
    return r->line->length;
}

int PointAtApi(void* ctx, uint64_t path, float progress, float out[3]) {
    ScriptWorld& w = World(ctx);
    if (!w.scene || !IdOk(path) || !out) return 0;
    std::string why;
    const auto r = PathWorldOf(*w.scene).ResolvePath(*w.scene, w.registry, static_cast<int>(path), &why);
    if (!r) {
        w.TellOnce(std::format("path:point:{}", path), "rm::Path::PointAt: " + why);
        return 0;
    }
    const float p = std::isfinite(progress) ? progress : 0.f;
    const Vec3 at = WorldPoseAt(*r->line, r->frame, p * r->line->length).position;
    out[0] = at.x;
    out[1] = at.y;
    out[2] = at.z;
    return 1;
}

const RmPathApi kTable{&PlayApi,        &StopApi,     &PlayingApi,     &SetSpeedApi, &SpeedApi,  &SetDistanceApi,
                       &DistanceApi,    &SetProgressApi, &ProgressApi, &LengthApi,   &PointAtApi};

// --- 版 2: 分岐と合流 ---------------------------------------------------------------------------

int SetRouteApi(void* ctx, uint64_t entity, uint64_t path) {
    ScriptWorld& w = World(ctx);
    if (!w.scene || !IdOk(entity) || (path != 0 && !IdOk(path))) return 0;
    std::string why;
    if (PathWorldOf(*w.scene).SetRoute(*w.scene, w.registry, static_cast<int>(entity), static_cast<int>(path), &why)) return 1;
    w.TellOnce(std::format("path:route:{}:{}", entity, path), "rm::Path::SetRoute: " + why);
    return 0;
}

uint64_t CurrentPathApi(void* ctx, uint64_t entity) {
    const PathFollower* f = Follower(ctx, entity);
    return f ? static_cast<uint64_t>(CurrentPathOf(*f)) : 0;
}

const RmPathApi2 kTable2{kTable, &SetRouteApi, &CurrentPathApi};

}  // namespace

const game_production::ScriptApiPart& ScriptPathPart() {
    static const game_production::ScriptApiPart part{RM_PART_PATH, RM_PART_PATH_VERSION, &kTable};
    return part;
}

const game_production::ScriptApiPart& ScriptPathPart2() {
    static const game_production::ScriptApiPart part{RM_PART_PATH, RM_PART_PATH_VERSION2, &kTable2};
    return part;
}

}  // namespace rm::path
