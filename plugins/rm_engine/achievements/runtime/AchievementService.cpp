#include "rm_engine/achievements/runtime/AchievementService.h"

#include "base/Log.h"
#include "base/Utf.h"
#include "platform/Shell.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <chrono>
#include <format>

namespace rm::achievements {

namespace fs = std::filesystem;
using game_production::ScriptWorld;

namespace {

constexpr int kCheckEveryFrames = 30;  // ほかの物がファイルを変えたかを見る間隔
constexpr size_t kNoticeMax = 32;      // 知らせの列の長さの上限 (取り消して取るを繰り返しても増え続けない)

int64_t UnixNow() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

}  // namespace

AchievementService::AchievementService(const game_production::PlayHost& host) : host_(host), now_(&UnixNow) {
    const AssetRef ref = host_.settings ? host_.settings->achievements : AssetRef{};
    if (ref.Empty()) {
        listMissing_ = true;
    } else {
        const auto bytes = host_.asset ? host_.asset(ref) : std::nullopt;
        std::string why = bytes ? std::string() : "ファイルがありません";
        const auto list = bytes ? ReadAchievementList(*bytes, &why) : std::nullopt;
        if (list) {
            list_ = *list;
        } else {
            listMissing_ = true;
            if (host_.log) host_.log(1, std::format("実績: ゲームの設定の「実績の一覧」を読めません: {}", why));
        }
    }
    if (host_.registry) {
        for (const auto& b : host_.registry->Contributions<AchievementBackend>(kAchievementBackendPoint)) backends_.push_back(b.item);
    }
}

AchievementService::~AchievementService() { SaveNow(); }

fs::path AchievementService::File() const { return folder_.empty() ? fs::path() : folder_ / kStateFileName; }

void AchievementService::Attach(ScriptWorld& world) {
    if (attached_) return;
    attached_ = true;
    folder_ = world.saveFolder;
    const fs::path file = File();
    std::error_code ec;
    if (file.empty() || !fs::exists(file, ec)) return;
    std::string why;
    const auto bytes = platform::ReadFileBytes(file, &why);
    const auto state = bytes ? ReadAchievementState(*bytes, &why) : std::nullopt;
    if (state) {
        state_ = *state;
    } else {
        log::Warn("実績: 記録 ({}) を読めないので、何も取っていない所から始めます: {}", PathToUtf8(file.filename()), why);
    }
    seen_ = fs::last_write_time(file, ec);
}

void AchievementService::ReloadIfChanged() {
    const fs::path file = File();
    if (file.empty() || dirty_) return;
    std::error_code ec;
    const auto when = fs::exists(file, ec) ? fs::last_write_time(file, ec) : fs::file_time_type{};
    if (ec || when == seen_) return;
    seen_ = when;
    if (when == fs::file_time_type{}) {  // 消された: 何も取っていない
        state_ = {};
        return;
    }
    std::string why;
    const auto bytes = platform::ReadFileBytes(file, &why);
    if (const auto state = bytes ? ReadAchievementState(*bytes, &why) : std::nullopt) state_ = *state;
}

bool AchievementService::SaveNow() {
    if (!dirty_) return true;
    dirty_ = false;
    const fs::path file = File();
    if (file.empty()) return true;
    std::error_code ec;
    fs::create_directories(folder_, ec);
    std::string why;
    if (!platform::WriteFileAtomic(file, WriteAchievementState(state_), &why)) {
        log::Warn("実績: 記録を書けません: {}", why);
        return false;
    }
    seen_ = fs::last_write_time(file, ec);
    return true;
}

void AchievementService::Frame(const game_production::PlayFrame& f) {
    if (f.world) Attach(*f.world);
    // 知らせの列: 出さない設定なら捨てる。出しているものは実際の時間で進め、出し終えたら次へ。
    if (!list_.notice.show || (list_.notice.hideWhenOutside && OutsideNotice())) {
        notices_.clear();
        noticeAge_ = 0;
    } else if (!notices_.empty() && !paused_) {
        noticeAge_ += f.world && f.world->unscaledDt > 0 ? f.world->unscaledDt : f.dt;
        if (noticeAge_ >= list_.notice.seconds) {
            notices_.erase(notices_.begin());
            noticeAge_ = 0;
        }
    }
    if (++framesSinceCheck_ >= kCheckEveryFrames) {
        framesSinceCheck_ = 0;
        ReloadIfChanged();
    }
    SaveNow();
}

const Achievement* AchievementService::Known(ScriptWorld& world, std::string_view id, const char* fn) {
    Attach(world);
    if (const Achievement* a = FindAchievement(list_, id)) return a;
    if (listMissing_) {
        world.TellOnce("achievements:nolist", std::format("rm::Achievements::{}: ゲームの設定の「実績の一覧」がありません (パネル「実績」で作ります)", fn));
    } else {
        world.TellOnce("achievements:" + std::string(id), std::format("rm::Achievements::{}: 一覧に無い実績の ID です: {}", fn, id));
    }
    return nullptr;
}

void AchievementService::Apply(ScriptWorld& world, const Achievement& a, const AchievementStep& step) {
    if (!step.changed) return;
    dirty_ = true;
    for (const AchievementBackend* b : backends_) {
        if (a.goal > 0 && b->progress) b->progress(a.id.c_str(), step.progress, a.goal);
        if (step.unlockedNow && b->unlocked) b->unlocked(a.id.c_str());
    }
    if (!step.unlockedNow) return;
    log::Info("実績を取りました: {}", a.id);
    game_production::QueuedEvent e;
    e.name = kUnlockedEvent;
    e.text = a.id;
    world.events.push_back(std::move(e));
    if (notices_.size() < kNoticeMax) notices_.push_back(a.id);
}

AchievementStep AchievementService::Unlock(ScriptWorld& world, std::string_view id) {
    const Achievement* a = Known(world, id, "Unlock");
    if (!a) return {};
    const AchievementStep step = achievements::Unlock(state_, list_, id, now_());
    Apply(world, *a, step);
    return step;
}

AchievementStep AchievementService::SetProgress(ScriptWorld& world, std::string_view id, int value) {
    const Achievement* a = Known(world, id, "SetProgress");
    if (!a) return {};
    const AchievementStep step = achievements::SetProgress(state_, list_, id, value, now_());
    Apply(world, *a, step);
    return step;
}

AchievementStep AchievementService::AddProgress(ScriptWorld& world, std::string_view id, int delta) {
    const Achievement* a = Known(world, id, "AddProgress");
    if (!a) return {};
    const AchievementStep step = achievements::AddProgress(state_, list_, id, delta, now_());
    Apply(world, *a, step);
    return step;
}

bool AchievementService::IsUnlocked(ScriptWorld& world, std::string_view id) {
    const Achievement* a = Known(world, id, "IsUnlocked");
    return a && achievements::IsUnlocked(state_, a->id);
}

int AchievementService::Progress(ScriptWorld& world, std::string_view id) {
    const Achievement* a = Known(world, id, "GetProgress");
    return a ? ProgressOf(state_, *a) : 0;
}

int AchievementService::Goal(ScriptWorld& world, std::string_view id) {
    const Achievement* a = Known(world, id, "Goal");
    return a ? a->goal : 0;
}

bool AchievementService::Clear(ScriptWorld& world, std::string_view id) {
    Attach(world);
    if (!ClearAchievement(state_, id)) return false;
    dirty_ = true;
    for (const AchievementBackend* b : backends_) {
        if (b->cleared) b->cleared(std::string(id).c_str());
    }
    return true;
}

void AchievementService::ClearAll(ScriptWorld& world) {
    Attach(world);
    if (!ClearAllAchievements(state_)) return;
    dirty_ = true;
    for (const AchievementBackend* b : backends_) {
        if (b->cleared) b->cleared(nullptr);
    }
}

const std::string* AchievementService::ShownNotice() const {
    if (notices_.empty() || !list_.notice.show || (list_.notice.hideWhenOutside && OutsideNotice())) return nullptr;
    return &notices_.front();
}

bool AchievementService::OutsideNotice() const {
    for (const AchievementBackend* b : backends_) {
        if (b->ownNotice && b->ownNotice()) return true;
    }
    return false;
}

std::unique_ptr<game_production::PlayService> CreateAchievementService(const game_production::PlayHost& host) {
    return std::make_unique<AchievementService>(host);
}

}  // namespace rm::achievements
