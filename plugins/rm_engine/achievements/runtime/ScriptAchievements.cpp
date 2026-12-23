// スクリプトの API (RMAchievements.h / RMAchievementsAbi.h): 実績のサービス (AchievementService) を通す。

#include "rm_engine/achievements/runtime/ScriptAchievements.h"

#include "rm_engine/achievements/runtime/AchievementService.h"
#include "rm_engine/achievements/runtime/sdk/RMAchievementsAbi.h"

namespace rm::achievements {

namespace {

using game_production::ScriptWorld;

ScriptWorld& World(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }

AchievementService* Service(void* ctx) {
    ScriptWorld& w = World(ctx);
    auto* s = w.services ? dynamic_cast<AchievementService*>(w.services->Find(kAchievementServiceName)) : nullptr;
    if (!s) w.TellOnce("achievements:none", "rm::Achievements: 実績のプラグインが動いていません");
    return s;
}

std::string_view Id(const char* id) { return id ? std::string_view(id) : std::string_view(); }

int Unlock(void* ctx, const char* id) {
    AchievementService* s = Service(ctx);
    return s && s->Unlock(World(ctx), Id(id)).known ? 1 : 0;
}
int IsUnlocked(void* ctx, const char* id) {
    AchievementService* s = Service(ctx);
    return s && s->IsUnlocked(World(ctx), Id(id)) ? 1 : 0;
}
int SetProgress(void* ctx, const char* id, int value) {
    AchievementService* s = Service(ctx);
    return s ? s->SetProgress(World(ctx), Id(id), value).progress : 0;
}
int AddProgress(void* ctx, const char* id, int delta) {
    AchievementService* s = Service(ctx);
    return s ? s->AddProgress(World(ctx), Id(id), delta).progress : 0;
}
int GetProgress(void* ctx, const char* id) {
    AchievementService* s = Service(ctx);
    return s ? s->Progress(World(ctx), Id(id)) : 0;
}
int Goal(void* ctx, const char* id) {
    AchievementService* s = Service(ctx);
    return s ? s->Goal(World(ctx), Id(id)) : 0;
}
int Clear(void* ctx, const char* id) {
    AchievementService* s = Service(ctx);
    return s && s->Clear(World(ctx), Id(id)) ? 1 : 0;
}
void ClearAll(void* ctx) {
    if (AchievementService* s = Service(ctx)) s->ClearAll(World(ctx));
}

constexpr RmAchievementsApi kTable{&Unlock, &IsUnlocked, &SetProgress, &AddProgress, &GetProgress, &Goal, &Clear, &ClearAll};

}  // namespace

const game_production::ScriptApiPart& ScriptAchievementsPart() {
    static const game_production::ScriptApiPart part{RM_PART_ACHIEVEMENTS, RM_PART_ACHIEVEMENTS_VERSION, &kTable};
    return part;
}

}  // namespace rm::achievements
