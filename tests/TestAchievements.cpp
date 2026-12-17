// 実績 (plugins/rm_engine/achievements) のテスト: 一覧のファイルの往復と ID の決まり (Steam の API 名)、取る・進み具合・取り消すの
// 計算、記録の保存の往復 (知らないキーと一覧から消えた ID を残す)、Play の間のサービス (イベント・保存・読み直し・つなぐ口)、
// スクリプトの部分、知らせの札の置き場所と列、書き出しの検査 (スクリプトが使う ID)。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "platform/Shell.h"
#include "rm_engine/achievements/runtime/AchievementService.h"
#include "rm_engine/achievements/runtime/Achievements.h"
#include "rm_engine/achievements/runtime/Id.h"
#include "rm_engine/achievements/runtime/Notice.h"
#include "rm_engine/achievements/runtime/ScriptAchievements.h"
#include "rm_engine/achievements/runtime/sdk/RMAchievementsAbi.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_ui/runtime/Id.h"

#include <cmath>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::achievements;
namespace fs = std::filesystem;

namespace {

Achievement Make(std::string id, int goal = 0) {
    Achievement a;
    a.id = std::move(id);
    a.goal = goal;
    game_ui::SetTextFor(a.name, "ja", "名前 " + a.id);
    return a;
}

AchievementList List() {
    AchievementList l;
    l.kind = kListKind;
    l.achievements = {Make("first_boss"), Make("kill_100", 100), Make("secret", 0)};
    l.achievements[2].hidden = true;
    return l;
}

}  // namespace

RM_TEST(Achievements_List_RoundTripAndSteamIds) {
    AchievementList l = List();
    l.notice.corner = NoticeCorner::TopCenter;
    l.notice.seconds = 6;
    l.achievements[0].icon.guid = "0123456789abcdef0123456789abcdef";
    // 知らないキー (後の版の物) も書き戻す。
    std::string bytes = WriteAchievementList(l);
    auto doc = json::Parse(bytes);
    CHECK(doc.has_value());
    if (!doc) return;
    doc->Set("future", "keep me");
    reflect::Unknowns unknowns;
    std::string why;
    const auto back = ReadAchievementList(json::Write(*doc), &why, &unknowns);
    CHECK(back.has_value() && why.empty());
    if (!back) return;
    CHECK(back->achievements.size() == 3 && back->achievements[1].goal == 100 && back->achievements[2].hidden);
    CHECK(back->notice.corner == NoticeCorner::TopCenter && back->notice.seconds == 6.f);
    CHECK(back->achievements[0].icon.guid == "0123456789abcdef0123456789abcdef");
    CHECK(WriteAchievementList(*back, &unknowns).find("keep me") != std::string::npos);
    // 違うファイル・壊れた JSON。
    CHECK(!ReadAchievementList(R"({"kind":"rm_engine.dialog"})", &why) && !why.empty());
    CHECK(!ReadAchievementList("{", &why));
    // ID の決まり: 英数字と _、1〜128 文字。
    CHECK(ValidAchievementId("ACH_WIN_ONE_GAME") && ValidAchievementId("a1_b2"));
    CHECK(!ValidAchievementId("") && !ValidAchievementId("has space") && !ValidAchievementId("ボス") && !ValidAchievementId("a-b"));
    CHECK(ValidAchievementId(std::string(kIdMaxLength, 'a')) && !ValidAchievementId(std::string(kIdMaxLength + 1, 'a')));
    // 一覧の問題: 空・使えない文字・同じ ID・目標の範囲。
    CHECK(CheckAchievementList(List()).empty());
    AchievementList bad = List();
    bad.achievements.push_back(Make(""));
    bad.achievements.push_back(Make("first_boss"));
    bad.achievements.push_back(Make("bad-id", -1));
    const auto problems = CheckAchievementList(bad);
    CHECK(problems.size() == 4);
    CHECK(problems.size() == 4 && problems[0].row == 3 && problems[1].row == 4 && problems[2].row == 5 && problems[3].row == 5);
    // 見本の一覧は問題なし。
    CHECK(CheckAchievementList(SampleAchievementList()).empty() && SampleAchievementList().achievements.size() == 2);
}

RM_TEST(Achievements_State_UnlockProgressClear) {
    const AchievementList l = List();
    AchievementState s;
    // 解除だけ: 取る・2 回目は変わらない。時刻を持つ。
    AchievementStep r = Unlock(s, l, "first_boss", 1000);
    CHECK(r.known && r.changed && r.unlockedNow && r.progress == 1);
    CHECK(IsUnlocked(s, "first_boss") && s.unlocked["first_boss"] == 1000);
    r = Unlock(s, l, "first_boss", 2000);
    CHECK(r.known && !r.changed && !r.unlockedNow && s.unlocked["first_boss"] == 1000);
    // 一覧に無い ID: 何もしない。
    r = Unlock(s, l, "nothing", 1);
    CHECK(!r.known && !r.changed && !IsUnlocked(s, "nothing"));
    // 進み具合: 足す・収める・届くと取る。
    r = AddProgress(s, l, "kill_100", 1, 10);
    CHECK(r.known && r.changed && !r.unlockedNow && r.progress == 1);
    r = SetProgress(s, l, "kill_100", -5, 10);
    CHECK(r.changed && r.progress == 0);
    r = SetProgress(s, l, "kill_100", 0, 10);
    CHECK(!r.changed && r.progress == 0);
    r = AddProgress(s, l, "kill_100", 99, 10);
    CHECK(r.progress == 99 && !IsUnlocked(s, "kill_100"));
    r = AddProgress(s, l, "kill_100", 5, 20);
    CHECK(r.unlockedNow && r.progress == 100 && IsUnlocked(s, "kill_100") && s.unlocked["kill_100"] == 20);
    // 取った後は下げても取ったまま (Steam と同じ)。
    r = SetProgress(s, l, "kill_100", 3, 30);
    CHECK(!r.changed && r.progress == 100 && IsUnlocked(s, "kill_100"));
    // 大きすぎる数を足しても溢れない。
    AchievementState big;
    AddProgress(big, l, "kill_100", 50, 1);
    r = AddProgress(big, l, "kill_100", 2147483647, 1);
    CHECK(r.unlockedNow && r.progress == 100);
    // 解除だけの物への SetProgress: 1 以上で取る。
    r = SetProgress(s, l, "secret", 0, 40);
    CHECK(!r.changed && !IsUnlocked(s, "secret"));
    r = SetProgress(s, l, "secret", 1, 40);
    CHECK(r.unlockedNow && IsUnlocked(s, "secret"));
    // 取り消す。
    CHECK(ClearAchievement(s, "kill_100") && !IsUnlocked(s, "kill_100") && ProgressOf(s, l.achievements[1]) == 0);
    CHECK(!ClearAchievement(s, "kill_100"));
    CHECK(ClearAllAchievements(s) && s.unlocked.empty() && s.progress.empty() && !ClearAllAchievements(s));
}

RM_TEST(Achievements_State_SaveRoundTrip) {
    const AchievementList l = List();
    AchievementState s;
    Unlock(s, l, "first_boss", 1767225600);
    AddProgress(s, l, "kill_100", 42, 1);
    s.unlocked["removed_from_list"] = 5;  // 一覧から消えた ID の記録も残す
    std::string bytes = WriteAchievementState(s);
    auto doc = json::Parse(bytes);
    CHECK(doc.has_value());
    if (!doc) return;
    doc->Set("future", 7);  // 知らないキー
    std::string why;
    const auto back = ReadAchievementState(json::Write(*doc), &why);
    CHECK(back.has_value());
    if (!back) return;
    CHECK(*back == s);
    CHECK(back->unlocked.at("first_boss") == 1767225600 && back->progress.at("kill_100") == 42 && back->unlocked.at("removed_from_list") == 5);
    CHECK(WriteAchievementState(*back).find("future") != std::string::npos);
    CHECK(!ReadAchievementState(R"({"kind":"rm_engine.save"})", &why) && !why.empty());
    CHECK(!ReadAchievementState("[", &why));
}

namespace {

// テストのつなぐ口 (Steam の代わり): 知らされた物を数える。
struct BackendLog {
    std::vector<std::string> unlocked, cleared;
    std::vector<std::pair<std::string, int>> progress;
    bool own = false;
};
BackendLog gBackend;
void BackendUnlocked(const char* id) { gBackend.unlocked.push_back(id); }
void BackendProgress(const char* id, int now, int) { gBackend.progress.push_back({id, now}); }
void BackendCleared(const char* id) { gBackend.cleared.push_back(id ? id : "*"); }
bool BackendOwn() { return gBackend.own; }
const AchievementBackend kTestBackend{"テスト", &BackendUnlocked, &BackendProgress, &BackendCleared, &BackendOwn};

// 実績のサービス (登録から)。セーブのフォルダは一時フォルダ。
struct Play {
    RuntimeRegistry registry;
    game_production::GameSettings settings;
    std::map<std::string, std::string> files;
    game_production::PlayServices services;
    game_production::Scene scene;
    game_production::ScriptWorld world;
    explicit Play(const fs::path& saves, bool withList = true, const AchievementList& list = List()) {
        const PluginId ids[] = {game_ui::kPluginId.Id(), kPluginId.Id()};
        RegisterRuntimeParts(registry, ids);
        registry.BeginPlugin(PluginId{"test", "steam"});
        registry.Contribute(kAchievementBackendPoint, kTestBackend);
        registry.EndPlugin();
        if (withList) {
            settings.achievements.guid = "list";
            files["list"] = WriteAchievementList(list);
        }
        game_production::PlayHost host;
        host.registry = &registry;
        host.settings = &settings;
        host.asset = [this](const AssetRef& r) -> std::optional<std::string> {
            const auto it = files.find(r.guid);
            return it == files.end() ? std::nullopt : std::optional<std::string>(it->second);
        };
        host.silent = true;
        services.Start(std::move(host));
        Service().SetClock([] { return int64_t{1767225600}; });
        world.scene = &scene;
        world.services = &services;
        world.saveFolder = saves;
        world.parts = game_production::ScriptApiParts(registry);
    }
    ~Play() { services.Stop(); }
    Play(const Play&) = delete;
    Play& operator=(const Play&) = delete;
    AchievementService& Service() { return *static_cast<AchievementService*>(services.Find(kAchievementServiceName)); }
    void Frame() {
        game_production::PlayFrame f{scene, 0, 1.f / 60};
        f.world = &world;
        services.Frame(f);
    }
};

}  // namespace

RM_TEST(Achievements_Service_ScriptEventsSaveAndBackend) {
    const fs::path saves = rmtest::TempPath(L"rm_achievements_saves");
    std::error_code ec;
    fs::remove_all(saves, ec);
    gBackend = {};
    const auto* api = static_cast<const RmAchievementsApi*>(ScriptAchievementsPart().table);
    CHECK(api != nullptr);
    if (!api) return;
    {
        Play p(saves);
        CHECK(p.services.Find(kAchievementServiceName) != nullptr);
        // 取る: イベント (e.text = ID)・知らせの列・つなぐ口。
        CHECK(api->unlock(&p.world, "first_boss") == 1 && api->isUnlocked(&p.world, "first_boss") == 1);
        CHECK(p.world.events.size() == 1 && p.world.events[0].name == kUnlockedEvent && p.world.events[0].text == "first_boss");
        CHECK(p.Service().Notices().size() == 1 && gBackend.unlocked.size() == 1 && gBackend.unlocked[0] == "first_boss");
        CHECK(api->unlock(&p.world, "first_boss") == 1 && p.world.events.size() == 1);  // 2 回目は何も起きない
        // 一覧に無い ID: 0・コンソールに 1 回。
        CHECK(api->unlock(&p.world, "nope") == 0 && p.world.told.count("achievements:nope") == 1);
        CHECK(api->getProgress(&p.world, "nope") == 0 && api->goal(&p.world, "nope") == 0);
        // 進み具合。
        CHECK(api->goal(&p.world, "kill_100") == 100);
        CHECK(api->addProgress(&p.world, "kill_100", 1) == 1 && api->setProgress(&p.world, "kill_100", 40) == 40);
        CHECK(api->getProgress(&p.world, "kill_100") == 40 && api->isUnlocked(&p.world, "kill_100") == 0);
        CHECK(gBackend.progress.size() == 2 && gBackend.progress[1].second == 40);
        // フレームの終わりに書く。
        p.Frame();
        CHECK(fs::exists(saves / kStateFileName));
        CHECK(!p.Service().OutsideNotice());
        gBackend.own = true;
        CHECK(p.Service().OutsideNotice());
        gBackend.own = false;
    }
    {
        // 次の Play (ゲームを開き直した): 記録を読む。
        Play p(saves);
        CHECK(api->isUnlocked(&p.world, "first_boss") == 1 && api->getProgress(&p.world, "kill_100") == 40);
        CHECK(api->addProgress(&p.world, "kill_100", 60) == 100 && api->isUnlocked(&p.world, "kill_100") == 1);
        CHECK(p.world.events.size() == 1 && p.world.events[0].text == "kill_100");
        CHECK(api->clear(&p.world, "first_boss") == 1 && api->clear(&p.world, "first_boss") == 0 && gBackend.cleared.size() == 1);
        // ほかの物 (パネルの「取り消す」) がファイルを書き換えた: しばらくして読み直す。
        p.Frame();
        std::string why;
        AchievementState outside;
        outside.unlocked["secret"] = 1;
        CHECK(platform::WriteFileAtomic(saves / kStateFileName, WriteAchievementState(outside), &why));
        fs::last_write_time(saves / kStateFileName, fs::file_time_type::clock::now() + std::chrono::seconds(5), ec);
        for (int i = 0; i < 40; ++i) p.Frame();
        CHECK(p.Service().State() == outside);
        api->clearAll(&p.world);
        CHECK(p.Service().State().unlocked.empty() && gBackend.cleared.back() == "*");
    }
    {
        // 終わるときに書いてある (ClearAll の後、フレームが来なくても)。
        std::string why;
        const auto bytes = platform::ReadFileBytes(saves / kStateFileName, &why);
        const auto state = bytes ? ReadAchievementState(*bytes, &why) : std::nullopt;
        CHECK(state.has_value() && state->unlocked.empty());
    }
    {
        // 一覧の無いゲーム: 何も取れず、1 回だけ知らせる。
        Play p(saves, false);
        CHECK(api->unlock(&p.world, "first_boss") == 0 && p.world.told.count("achievements:nolist") == 1);
    }
    fs::remove_all(saves, ec);
}

RM_TEST(Achievements_NoticePlace) {
    const Vec2 screen{1280, 720};
    const float h = 720 * kNoticeHeightRatio, m = 720 * kNoticeMarginRatio, w = h * kNoticeWidthRatio;
    // 右下: 止まっている間は隅の決まった所。始めは画面の右の外から入り、終わりにまた外へ。
    const NoticePlace mid = PlaceNotice(NoticeCorner::BottomRight, screen, 2, 4);
    CHECK(mid.visible && mid.alpha == 1);
    CHECK(std::abs(mid.x - (1280 - m - w)) < 0.01f && std::abs(mid.y - (720 - m - h)) < 0.01f && std::abs(mid.h - h) < 0.01f);
    const NoticePlace start = PlaceNotice(NoticeCorner::BottomRight, screen, 0, 4);
    CHECK(!start.visible && start.x >= 1280 - 0.01f);
    const NoticePlace sliding = PlaceNotice(NoticeCorner::BottomRight, screen, kNoticeSlide * 0.5f, 4);
    CHECK(sliding.visible && sliding.alpha > 0 && sliding.alpha < 1 && sliding.x > mid.x && sliding.x < 1280);
    const NoticePlace leaving = PlaceNotice(NoticeCorner::BottomRight, screen, 4 - kNoticeSlide * 0.5f, 4);
    CHECK(leaving.visible && leaving.alpha < 1 && leaving.x > mid.x);
    CHECK(!PlaceNotice(NoticeCorner::BottomRight, screen, 4, 4).visible && !PlaceNotice(NoticeCorner::BottomRight, screen, -1, 4).visible);
    // 左上: 左の外から。上の真ん中: 真ん中で、上から下りてくる。
    const NoticePlace tl = PlaceNotice(NoticeCorner::TopLeft, screen, 2, 4);
    CHECK(std::abs(tl.x - m) < 0.01f && std::abs(tl.y - m) < 0.01f);
    CHECK(PlaceNotice(NoticeCorner::TopLeft, screen, kNoticeSlide * 0.5f, 4).x < m);
    const NoticePlace tc = PlaceNotice(NoticeCorner::TopCenter, screen, 2, 4);
    CHECK(std::abs(tc.x - (1280 - w) * 0.5f) < 0.01f && std::abs(tc.y - m) < 0.01f);
    CHECK(PlaceNotice(NoticeCorner::TopCenter, screen, kNoticeSlide * 0.5f, 4).y < m);
    // 細い画面: 幅は画面からはみ出さない。画面が無い・長さ 0: 出さない。
    CHECK(PlaceNotice(NoticeCorner::BottomLeft, Vec2{300, 720}, 2, 4).w <= 300 * 0.9f + 0.01f);
    CHECK(!PlaceNotice(NoticeCorner::BottomLeft, Vec2{0, 0}, 2, 4).visible && !PlaceNotice(NoticeCorner::BottomLeft, screen, 0.1f, 0).visible);
}

RM_TEST(Achievements_NoticeQueue) {
    const fs::path saves = rmtest::TempPath(L"rm_achievements_notice");
    std::error_code ec;
    fs::remove_all(saves, ec);
    gBackend = {};
    const auto* api = static_cast<const RmAchievementsApi*>(ScriptAchievementsPart().table);
    if (!api) return;
    {
        Play p(saves);
        CHECK(p.Service().ShownNotice() == nullptr);
        api->unlock(&p.world, "first_boss");
        api->setProgress(&p.world, "kill_100", 100);
        // 古い順に 1 枚ずつ。実際の時間で進み、⏸ の間は止まる。
        CHECK(p.Service().ShownNotice() && *p.Service().ShownNotice() == "first_boss");
        p.world.unscaledDt = 1;
        p.Frame();
        CHECK(std::abs(p.Service().NoticeAge() - 1) < 0.001f);
        p.services.SetPaused(true);
        p.Frame();
        CHECK(std::abs(p.Service().NoticeAge() - 1) < 0.001f);
        p.services.SetPaused(false);
        for (int i = 0; i < 3; ++i) p.Frame();  // 4 秒 (既定) で次へ
        CHECK(p.Service().ShownNotice() && *p.Service().ShownNotice() == "kill_100" && p.Service().NoticeAge() == 0);
        for (int i = 0; i < 4; ++i) p.Frame();
        CHECK(p.Service().ShownNotice() == nullptr && p.Service().Notices().empty());
        // 外のつなぎが自分の知らせを出す (Steam のオーバーレイ): 札は出さず、列も捨てる。
        api->unlock(&p.world, "secret");
        gBackend.own = true;
        CHECK(p.Service().ShownNotice() == nullptr);
        p.Frame();
        CHECK(p.Service().Notices().empty());
        gBackend.own = false;
    }
    {
        // 一覧の「知らせを出す」がオフ: 出さない (イベントは届く)。
        fs::remove_all(saves, ec);
        AchievementList quiet = List();
        quiet.notice.show = false;
        Play p(saves, true, quiet);
        api->unlock(&p.world, "first_boss");
        CHECK(p.world.events.size() == 1 && p.Service().ShownNotice() == nullptr);
        p.Frame();
        CHECK(p.Service().Notices().empty());
    }
    fs::remove_all(saves, ec);
}

RM_TEST(Achievements_ExportFindsUnknownIds) {
    const std::string src = R"(
        rm::Achievements::Unlock("first_boss");
        if (rm::Achievements::IsUnlocked( "secret" )) {}
        rm::Achievements::AddProgress("kill_100", 2);
        rm::Achievements::Unlock("typo_boss");
        rm::Achievements::Unlock("typo_boss");
        rm::Achievements::Unlock(name);          // 変数: 見えない
        Achievements :: SetProgress ("kill_10O", 3);
    )";
    const auto ids = AchievementIdsInSource(src);
    CHECK((ids == std::vector<std::string>{"first_boss", "secret", "kill_100", "typo_boss", "kill_10O"}));
    const AchievementList list = List();
    CHECK(ExportProblems(list, {"rm::Achievements::Unlock(\"first_boss\");"}).empty());
    const auto problems = ExportProblems(list, {src, src});
    CHECK(problems.size() == 2);  // typo_boss と kill_10O を 1 回ずつ
    CHECK(problems.size() == 2 && problems[0].find("typo_boss") != std::string::npos && problems[1].find("kill_10O") != std::string::npos);
    // 一覧そのものの問題も止める。
    AchievementList bad = List();
    bad.achievements[1].id = "first_boss";
    CHECK(ExportProblems(bad, {}).size() == 1);
}
