// タイムライン (docs/TIMELINE.md) のテスト: 純粋な計算 (キーの間・止まる・差・帯・イベントの通過・時間の進め方)、
// ファイルの読み書き、システム「タイムライン」が 3D の物を動かし・有効を切り替え・イベントと TimelineDone を送る、
// 終わったら (最後のまま / 戻す / 繰り返す)、役の割り当てと同じ名前の物、スクリプトの表 (Play / Seek / Skip / Stop)。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/timeline/runtime/Director.h"
#include "rm_engine/timeline/runtime/Id.h"
#include "rm_engine/timeline/runtime/Register.h"
#include "rm_engine/timeline/runtime/ScriptTimeline.h"
#include "rm_engine/timeline/runtime/Timeline.h"
#include "rm_engine/timeline/runtime/TimelineWorld.h"
#include "rm_engine/timeline/runtime/sdk/RMTimelineAbi.h"
#include "rm_engine/tween/runtime/Id.h"
#include "rm_engine/tween/runtime/Register.h"
#include "rm_engine/tween_x_3d/runtime/Id.h"
#include "rm_engine/tween_x_3d/runtime/Register.h"

#include <cmath>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::timeline;
using game_production::Scene;
using game_production::SystemRunner;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }

TimelineKey Key(float t, Vec3 p, KeyEase ease = KeyEase::Linear) {
    TimelineKey k;
    k.time = t;
    k.position = p;
    k.ease = ease;
    return k;
}

template <class T>
T& Get(Scene& s, int id) {
    return *static_cast<T*>(s.Find(id)->FindComponent(reflect::TypeOf<T>().name)->value.Get());
}
template <class T>
T& Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return Get<T>(s, id);
}

void Register(RuntimeRegistry& r, const PluginIdLiteral& id, void (*fn)(RuntimeRegistry&)) {
    r.BeginPlugin(id.Id());
    fn(r);
    r.EndPlugin();
}

// 1 つのタイムラインのファイルを guid "tl" として読ませるホスト。
struct Host {
    RuntimeRegistry registry;
    std::string bytes;
    game_production::AssetAccess assets;
    SystemRunner runner;
    Host() {
        Register(registry, tween::kPluginId, &tween::RegisterRuntime);
        Register(registry, tween_x_3d::kPluginId, &tween_x_3d::RegisterRuntime);
        Register(registry, timeline::kPluginId, &timeline::RegisterRuntime);
        assets.bytes = [this](const AssetRef& ref) -> std::optional<std::string> {
            if (ref.guid == "tl") return bytes;
            return std::nullopt;
        };
        assets.name = [](const AssetRef& ref) { return ref.guid == "tl" ? std::string("Opening") : std::string(); };
        runner.SetSystems(game_production::RegisteredSystems(registry));
        runner.SetRegistry(&registry);
        runner.SetAssets(assets);
    }
};

void Types(Scene& s) { s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<Director>()}); }

}  // namespace

RM_TEST(Timeline_SampleKeysEasesAndHolds) {
    std::vector<TimelineKey> keys{Key(2, {10, 0, 0}), Key(0, {0, 0, 0})};  // 順でなくてよい
    CHECK(!SampleMotion({}, 1).has_value());
    CHECK(Near(SampleMotion(keys, -1)->position.x, 0));
    CHECK(Near(SampleMotion(keys, 1)->position.x, 5));
    CHECK(Near(SampleMotion(keys, 2)->position.x, 10));
    CHECK(Near(SampleMotion(keys, 9)->position.x, 10));  // 最後の後は最後の値
    // 曲線は「次のキーまで」: 最初のキーの曲線を使う。
    keys[1].ease = KeyEase::InOut;
    CHECK(Near(SampleMotion(keys, 1)->position.x, 5) && SampleMotion(keys, 0.5f)->position.x < 2.5f);
    // 止まる: 次のキーの時刻までそのまま、そこで跳ぶ。
    keys[1].ease = KeyEase::Hold;
    CHECK(Near(SampleMotion(keys, 1.99f)->position.x, 0) && Near(SampleMotion(keys, 2)->position.x, 10));
    // 同じ時刻のキー 2 つ: 後のものに跳ぶ (割らない)。
    std::vector<TimelineKey> same{Key(1, {1, 0, 0}), Key(1, {2, 0, 0})};
    CHECK(Near(SampleMotion(same, 1)->position.x, 1) && Near(SampleMotion(same, 1.5f)->position.x, 2));
    CHECK(Near(EaseKey(KeyEase::Linear, 0.25f), 0.25f) && EaseKey(KeyEase::Hold, 0.99f) == 0.f && EaseKey(KeyEase::Hold, 1) == 1.f);
}

RM_TEST(Timeline_RelativeSpaceAddsAndScales) {
    const MotionValue start{{1, 2, 3}, {0, 90, 0}, {2, 2, 2}};
    const MotionValue sampled{{0, 1, 0}, {0, 45, 0}, {1.5f, 1, 1}};
    const MotionValue abs = ApplySpace(MotionSpace::Absolute, sampled, start);
    CHECK(abs == sampled);
    const MotionValue rel = ApplySpace(MotionSpace::Relative, sampled, start);
    CHECK(Near(rel.position.y, 3) && Near(rel.rotation.y, 135) && Near(rel.scale.x, 3) && Near(rel.scale.y, 2));
    // 逆: 物の値からキーの値。
    const MotionValue back = KeyFromValue(MotionSpace::Relative, rel, start);
    CHECK(Near(back.position.y, 1) && Near(back.rotation.y, 45) && Near(back.scale.x, 1.5f));
    const MotionValue zero = KeyFromValue(MotionSpace::Relative, rel, MotionValue{{0, 0, 0}, {0, 0, 0}, {0, 1, 1}});
    CHECK(Near(zero.scale.x, 1));  // 基準が 0 の大きさは 1
}

RM_TEST(Timeline_SpansEventsAndTimeSteps) {
    std::vector<TimelineSpan> spans{{1, 2}, {4, 3}};  // 2 つ目は逆に書いた
    CHECK(!ActiveAt(spans, 0.5f) && ActiveAt(spans, 1) && ActiveAt(spans, 1.9f) && !ActiveAt(spans, 2) && ActiveAt(spans, 3.5f));
    CHECK(!ActiveAt({}, 1));

    std::vector<TimelineEvent> ev(3);
    ev[0].time = 2;
    ev[1].time = 0;
    ev[2].time = 1;
    CHECK((EventsCrossed(ev, 0, 2) == std::vector<size_t>{2, 0}));  // 時刻の順・0 ちょうどは入らない
    CHECK((EventsCrossed(ev, 0, 2, true) == std::vector<size_t>{1, 2, 0}));
    CHECK((EventsCrossed(ev, 1, 1.5f).empty()));
    CHECK((EventsCrossed(ev, 2, 1).empty()));

    TimeStep s = StepTime(1, 0.5f, 5, false);
    CHECK(Near(s.time, 1.5f) && !s.finished && s.wraps == 0);
    s = StepTime(4.8f, 0.5f, 5, false);
    CHECK(Near(s.time, 5) && s.finished);
    s = StepTime(4.8f, 0.5f, 5, true);
    CHECK(Near(s.time, 0.3f) && !s.finished && s.wraps == 1);
    s = StepTime(0, 11, 5, true);
    CHECK(Near(s.time, 1) && s.wraps == 2);
    s = StepTime(1, -3, 5, false);
    CHECK(Near(s.time, 1));
    s = StepTime(0, 1, 0, false);
    CHECK(s.finished);
}

RM_TEST(Timeline_FileRoundTripKeepsUnknownKeys) {
    TimelineFile f = FreshTimeline();
    f.length = 3;
    TimelineTrack t;
    t.role = "扉";
    t.keys = {Key(0, {0, 0, 0}), Key(3, {0, 3, 0}, KeyEase::Hold)};
    f.tracks.push_back(t);
    const std::string bytes = WriteTimeline(f);
    reflect::Unknowns u;
    std::optional<TimelineFile> back = ReadTimeline(bytes, nullptr, &u);
    CHECK(back && back->tracks.size() == 1 && back->tracks[0].role == "扉" && back->tracks[0].keys[1].ease == KeyEase::Hold && Near(back->length, 3));
    // 知らないキーは書き戻す (憲法 6)。
    std::string withNew = bytes;
    withNew.insert(withNew.find('{') + 1, "\"future\": 7, ");
    reflect::Unknowns u2;
    std::optional<TimelineFile> f2 = ReadTimeline(withNew, nullptr, &u2);
    CHECK(f2 && WriteTimeline(*f2, &u2).find("\"future\"") != std::string::npos);
    std::string err;
    CHECK(!ReadTimeline("{\"kind\": \"x\"}", &err) && !err.empty());
    CHECK(!ReadTimeline("not json", &err));
    CHECK(Near(LengthOf(TimelineFile{}), 5) && Near(LengthOf(TimelineFile{.length = -1}), 0.1f));
}

RM_TEST(Timeline_SystemMovesTogglesSendsEventsAndFinishes) {
    Host h;
    TimelineFile f = FreshTimeline();
    f.length = 2;
    TimelineTrack move;
    move.role = "扉";
    move.keys = {Key(0, {0, 0, 0}), Key(2, {0, 4, 0})};
    TimelineTrack active;
    active.role = "灯り";
    active.kind = TrackKind::Active;
    active.spans = {{0.5f, 1.5f}};
    TimelineTrack events;
    events.kind = TrackKind::Event;  // 役が空: 部品を持つ物へ
    events.events = {TimelineEvent{0, "Start", 1, "a"}, TimelineEvent{1, "Middle", 2, "b"}};
    f.tracks = {move, active, events};
    h.bytes = WriteTimeline(f);

    Scene s;
    Types(s);
    const int door = s.Create("Door_01");
    Add<space3d::Transform>(s, door);
    const int lamp = s.Create("灯り");  // 割り当てが無い: 同じ名前の物
    Add<space3d::Transform>(s, lamp);
    const int director = s.Create("演出");
    Director& d = Add<Director>(s, director);
    d.timeline.guid = "tl";
    d.bindings = {TimelineBinding{"扉", EntityRef{static_cast<uint64_t>(door)}}};

    h.runner.Advance(s, 0.0, 0);  // 始めた最初のフレーム: 時刻 0 のイベント
    CHECK(h.runner.Events().size() == 1 && h.runner.Events()[0].name == "Start" && h.runner.Events()[0].target == director &&
          h.runner.Events()[0].text == "a" && h.runner.Events()[0].number == 1);
    CHECK(!s.Find(lamp)->data.active);  // 帯の前: 無効
    h.runner.Advance(s, 1.0, 0);
    const space3d::Transform& t = Get<space3d::Transform>(s, door);
    CHECK(Near(t.position.y, 2) && s.Find(lamp)->data.active);
    CHECK(h.runner.Events().size() == 1 && h.runner.Events()[0].name == "Middle");
    TimelineWorld& world = TimelineWorldOf(s);
    CHECK(world.Playing(director) && Near(world.Time(director), 1) && Near(world.Length(director), 2));
    h.runner.Advance(s, 1.5, 0);  // 終わり (最後のまま)
    CHECK(Near(t.position.y, 4) && !s.Find(lamp)->data.active && !world.Playing(director));
    CHECK(h.runner.Events().size() == 1 && h.runner.Events()[0].name == "TimelineDone" && h.runner.Events()[0].text == "Opening" &&
          h.runner.Events()[0].target == director);
    h.runner.Advance(s, 1.0, 0);
    CHECK(h.runner.Events().empty() && Near(t.position.y, 4));
}

RM_TEST(Timeline_AfterEndRestoreLoopAndRelative) {
    Host h;
    TimelineFile f = FreshTimeline();
    f.length = 1;
    TimelineTrack move;
    move.role = "箱";
    move.space = MotionSpace::Relative;
    move.keys = {Key(0, {0, 0, 0}), Key(1, {2, 0, 0})};
    TimelineTrack ev;
    ev.kind = TrackKind::Event;
    ev.events = {TimelineEvent{0.5f, "Half", 0, ""}};
    f.tracks = {move, ev};
    h.bytes = WriteTimeline(f);

    Scene s;
    Types(s);
    const int box = s.Create("箱");
    Add<space3d::Transform>(s, box).position = {10, 0, 0};
    const int director = s.Create("演出");
    Director& d = Add<Director>(s, director);
    d.timeline.guid = "tl";
    d.afterEnd = AfterEnd::Restore;
    const space3d::Transform& t = Get<space3d::Transform>(s, box);

    h.runner.Advance(s, 0.5, 0);
    CHECK(Near(t.position.x, 11));  // 差: 始めの 10 に足す
    h.runner.Advance(s, 0.6, 0);
    CHECK(Near(t.position.x, 10));  // 終わったら戻す
    bool done = false;
    for (const auto& e : h.runner.Events()) done = done || e.name == "TimelineDone";
    CHECK(done);

    // 繰り返す: 終わりを越えると始めに戻り、イベントは毎回届き、TimelineDone は届かない。
    Get<Director>(s, director).afterEnd = AfterEnd::Loop;
    TimelineWorld& world = TimelineWorldOf(s);
    CHECK(world.Play(s, director));
    h.runner.Advance(s, 0.75, 0);
    CHECK(Near(t.position.x, 11.5f));
    h.runner.Advance(s, 0.5, 0);  // 1.25 → 0.25 (戻った)
    CHECK(Near(t.position.x, 10.5f) && world.Playing(director));
    int halves = 0;
    for (const auto& e : h.runner.Events()) {
        if (e.name == "Half") ++halves;
        CHECK(e.name != "TimelineDone");
    }
    CHECK(halves == 0);  // 0.75 → 1.0 → 0.25: Half (0.5) は通らない
    h.runner.Advance(s, 0.5, 0);
    CHECK(h.runner.Events().size() == 1 && h.runner.Events()[0].name == "Half");
}

RM_TEST(Timeline_ScriptTableSeeksSkipsAndStops) {
    Host h;
    TimelineFile f = FreshTimeline();
    f.length = 4;
    TimelineTrack move;
    move.role = "扉";
    move.keys = {Key(0, {0, 0, 0}), Key(4, {0, 8, 0})};
    TimelineTrack ev;
    ev.kind = TrackKind::Event;
    ev.role = "扉";  // 役の物へ
    ev.events = {TimelineEvent{1, "One", 0, ""}, TimelineEvent{3, "Three", 0, ""}};
    f.tracks = {move, ev};
    h.bytes = WriteTimeline(f);

    Scene s;
    Types(s);
    const int door = s.Create("扉");
    Add<space3d::Transform>(s, door);
    const int director = s.Create("演出");
    Director& d = Add<Director>(s, director);
    d.timeline.guid = "tl";
    d.playOnStart = false;
    const space3d::Transform& t = Get<space3d::Transform>(s, door);

    h.runner.Advance(s, 1.0, 0);
    CHECK(Near(t.position.y, 0) && h.runner.Events().empty());  // Play で始めない

    game_production::ScriptWorld w;
    w.scene = &s;
    w.registry = &h.registry;
    const auto* api = static_cast<const RmTimelineApi*>(ScriptTimelinePart().table);
    CHECK(api->command(&w, static_cast<uint64_t>(door), RM_TIMELINE_PLAY, nullptr, 0) == 0);  // 部品が無い
    CHECK(api->command(&w, static_cast<uint64_t>(director), RM_TIMELINE_PLAY, nullptr, 0) == 1);
    CHECK(api->query(&w, static_cast<uint64_t>(director), RM_TIMELINE_PLAYING) == 1.f);
    CHECK(api->query(&w, static_cast<uint64_t>(director), RM_TIMELINE_LENGTH) == 0.f);  // まだ読んでいない
    h.runner.Advance(s, 1.5, 0);
    CHECK(Near(t.position.y, 3) && h.runner.Events().size() == 1 && h.runner.Events()[0].name == "One" && h.runner.Events()[0].target == door &&
          h.runner.Events()[0].entity == director);
    CHECK(Near(api->query(&w, static_cast<uint64_t>(director), RM_TIMELINE_LENGTH), 4));
    // 時刻へ飛ぶ: イベントは送らない。止めても時刻へ飛べる (見せる)。
    CHECK(api->command(&w, static_cast<uint64_t>(director), RM_TIMELINE_PAUSE, nullptr, 0) == 1);
    CHECK(api->command(&w, static_cast<uint64_t>(director), RM_TIMELINE_SEEK, nullptr, 3.5f) == 1);
    h.runner.Advance(s, 0.1, 0);
    CHECK(Near(t.position.y, 7) && h.runner.Events().empty() && !TimelineWorldOf(s).Playing(director));
    CHECK(Near(api->query(&w, static_cast<uint64_t>(director), RM_TIMELINE_TIME), 3.5f));
    // 始めに戻して流し、飛ばす: 飛ばした分のイベント (One・Three) を順に送り、最後の値・TimelineDone。
    CHECK(api->command(&w, static_cast<uint64_t>(director), RM_TIMELINE_STOP, nullptr, 0) == 1);
    CHECK(api->command(&w, static_cast<uint64_t>(director), RM_TIMELINE_PLAY, nullptr, 0) == 1);
    h.runner.Advance(s, 0.5, 0);
    CHECK(Near(t.position.y, 1));
    CHECK(api->command(&w, static_cast<uint64_t>(director), RM_TIMELINE_SKIP, nullptr, 0) == 1);
    h.runner.Advance(s, 0.1, 0);
    const auto& ev2 = h.runner.Events();
    CHECK(ev2.size() == 3 && ev2[0].name == "One" && ev2[1].name == "Three" && ev2[2].name == "TimelineDone");
    CHECK(Near(t.position.y, 8) && !TimelineWorldOf(s).Playing(director));
    // 別のタイムラインに差し替え: 読めない物は止まる (コンソールに 1 回)。
    AssetRef other{"nothing"};
    CHECK(TimelineWorldOf(s).Play(s, director, &other));
    h.runner.Advance(s, 0.1, 0);
    CHECK(!TimelineWorldOf(s).Playing(director));
}
