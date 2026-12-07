// 道の分岐と合流 (docs/PATH.md 8 章。段階 ③) のテスト: 枝はグローバル変数が on なら移り off なら今の道のまま、
// スクリプトの SetRoute は 1 回だけ変数より強い、合流は合流する点の道のりに着いてその点の待つ・イベント・枝を行う、
// 長さのほとんど無い輪は止めて 1 回知らせる、輪の道の枝、枝の終わりの「始めに戻る」は「道」の始めへ、
// スクリプトの表の版 2 (SetRoute・CurrentPath)、エディターのつなぎの破線 (PathLinks・DashedLine)。

#include "Test.h"

#include "base/Log.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Globals.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/paths/editor/PathEdit.h"
#include "rm_engine/paths/runtime/Id.h"
#include "rm_engine/paths/runtime/PathComponents.h"
#include "rm_engine/paths/runtime/PathMath.h"
#include "rm_engine/paths/runtime/PathWorld.h"
#include "rm_engine/paths/runtime/Register.h"
#include "rm_engine/paths/runtime/sdk/RMPathAbi.h"
#include "rm_engine/path_x_3d/runtime/Id.h"
#include "rm_engine/path_x_3d/runtime/Register.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <atomic>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::path;
using game_production::Scene;
using game_production::SystemRunner;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }
bool Near(Vec3 a, Vec3 b, float eps = 1e-3f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps); }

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

PathPoint Point(Vec3 at, std::string event = {}, int branch = 0, std::string branchSwitch = {}, float wait = 0) {
    PathPoint p;
    p.position = at;
    p.event = std::move(event);
    p.branch.id = static_cast<uint64_t>(branch);
    p.branchSwitch = std::move(branchSwitch);
    p.wait = wait;
    return p;
}

Path Line(std::vector<PathPoint> points, PathShape shape = PathShape::Line) {
    Path p;
    p.shape = shape;
    p.smooth = false;
    p.points = std::move(points);
    return p;
}

PathFollower Follower(int path, float speed, PathEnd end) {
    PathFollower f;
    f.path.id = static_cast<uint64_t>(path);
    f.speed = speed;
    f.end = end;
    return f;
}

// 純粋な進め方のための道の集まり (id → 道) と、bool のグローバル変数と、知らせ。
struct Net {
    std::map<int, Path> paths;
    std::map<int, PathLine> lines;
    std::map<std::string, bool> flags;
    std::vector<std::string> told;

    void Put(int id, Path p) {
        lines[id] = BakePath(p, false);
        paths[id] = std::move(p);
    }
    PathRouting Routing(int own) {
        PathRouting r;
        r.own = own;
        r.leg = [this](int e, std::string* why) -> PathLeg {
            const auto it = paths.find(e);
            if (it == paths.end() || !lines.at(e).Valid()) {
                if (why) *why = "無い道";
                return {};
            }
            return LegOf(it->second, lines.at(e));
        };
        r.flag = [this](const std::string& name) -> std::optional<bool> {
            const auto it = flags.find(name);
            if (it == flags.end()) return std::nullopt;
            return it->second;
        };
        r.tell = [this](const std::string& key, const std::string& text) { told.push_back(key + " " + text); };
        return r;
    }
    PathFollower Begin(int own, float speed, PathEnd end) {
        PathFollower f = Follower(own, speed, end);
        BeginFollower(f, lines.at(own));
        return f;
    }
};

bool Has(const std::vector<std::string>& told, const std::string& part) {
    for (const std::string& t : told) {
        if (t.find(part) != std::string::npos) return true;
    }
    return false;
}

}  // namespace

// --- 純粋: 進め方 (StepFollower の分岐と合流) ---------------------------------------------------------

RM_TEST(PathBranch_TakesTheBranchWhenTheGlobalIsOnAndStaysWhenOff) {
    constexpr int kMain = 1, kSide = 2;
    Net net;
    net.Put(kMain, Line({Point({0, 0, 0}), Point({10, 0, 0}, "Fork", kSide, "side"), Point({20, 0, 0})}));
    net.Put(kSide, Line({Point({10, 0, 0}), Point({10, 0, 10}, "SideEnd")}));
    const PathRouting routing = net.Routing(kMain);

    // on: 点 1 で待ち終えて (イベントを送って) から、枝の始めの点に着く。
    net.flags["side"] = true;
    PathFollower f = net.Begin(kMain, 10, PathEnd::Stop);
    CHECK(f.onPath == 0 && CurrentPathOf(f) == kMain);
    std::vector<PathArrival> got;
    PathStep moved = StepFollower(f, routing, 1.0f, &got);
    CHECK(f.onPath == kSide && CurrentPathOf(f) == kSide && Near(f.distance, 0) && f.atPoint == 0 && moved.hops == 1);
    CHECK(got.size() == 1 && got[0].event == "Fork" && got[0].point == 1 && got[0].path == kMain);
    StepFollower(f, routing, 0.5f, &got);
    CHECK(Near(f.distance, 5) && f.onPath == kSide);
    // 枝の終わり (合流なし): 「端に着いたら」のとおり (止まる)。イベントは枝の道の物から。
    moved = StepFollower(f, routing, 1.0f, &got);
    CHECK(moved.finished && !f.playing && f.onPath == kSide && Near(f.distance, 10));
    CHECK(got.size() == 2 && got[1].event == "SideEnd" && got[1].path == kSide);

    // off: 今の道のまま。
    net.flags["side"] = false;
    PathFollower g = net.Begin(kMain, 10, PathEnd::Stop);
    StepFollower(g, routing, 1.5f, nullptr);
    CHECK(g.onPath == 0 && Near(g.distance, 15));

    // 変数が無い: 枝へは行かず、知らせる。
    net.flags.clear();
    PathFollower h = net.Begin(kMain, 10, PathEnd::Stop);
    StepFollower(h, routing, 1.5f, nullptr);
    CHECK(h.onPath == 0 && Near(h.distance, 15) && Has(net.told, "side"));

    // 段階 ① の StepFollower (道 1 本) は枝を見ない。
    net.flags["side"] = true;
    PathFollower k = net.Begin(kMain, 10, PathEnd::Stop);
    StepFollower(k, net.lines.at(kMain), net.paths.at(kMain).points, 1.5f, nullptr);
    CHECK(k.onPath == 0 && Near(k.distance, 15));
}

RM_TEST(PathBranch_SetRouteDecidesTheNextBranchOnceOverTheGlobal) {
    constexpr int kMain = 1, kSide = 2;
    Net net;
    net.Put(kMain, Line({Point({0, 0, 0}), Point({10, 0, 0}, {}, kSide, "side"), Point({20, 0, 0}), Point({30, 0, 0}, {}, kSide, "side"),
                         Point({40, 0, 0})}));
    net.Put(kSide, Line({Point({0, 0, 0}), Point({0, 0, 5})}));
    const PathRouting routing = net.Routing(kMain);

    // 変数は on だが、スクリプトが「今の道のまま」(0) と決めた: 次の分岐だけ今の道のまま。その次は変数のとおり。
    net.flags["side"] = true;
    PathFollower f = net.Begin(kMain, 10, PathEnd::Stop);
    f.routeSet = true;
    f.route = 0;
    StepFollower(f, routing, 1.5f, nullptr);
    CHECK(f.onPath == 0 && Near(f.distance, 15) && !f.routeSet);
    StepFollower(f, routing, 1.5f, nullptr);
    CHECK(f.onPath == kSide && Near(f.distance, 0));

    // 変数は off だが、スクリプトが枝を決めた: 枝へ。
    net.flags["side"] = false;
    PathFollower g = net.Begin(kMain, 10, PathEnd::Stop);
    g.routeSet = true;
    g.route = kSide;
    StepFollower(g, routing, 1.0f, nullptr);
    CHECK(g.onPath == kSide && !g.routeSet);

    // その点の枝と違う道を決めた: 今の道のまま (1 回で消える)。
    net.flags["side"] = true;
    PathFollower h = net.Begin(kMain, 10, PathEnd::Stop);
    h.routeSet = true;
    h.route = 99;
    StepFollower(h, routing, 1.5f, nullptr);
    CHECK(h.onPath == 0 && !h.routeSet);
    StepFollower(h, routing, 1.5f, nullptr);
    CHECK(h.onPath == kSide);

    // Play の始め (BeginFollower) は、今の道と決めた分岐を消す。
    h.routeSet = true;
    BeginFollower(h, net.lines.at(kMain));
    CHECK(h.onPath == 0 && !h.routeSet && Near(h.distance, 0));
}

RM_TEST(PathBranch_MergeLandsAtThePointDistanceAndProcessesItsBranch) {
    constexpr int kMain = 1, kSide = 2, kThird = 3;
    Net net;
    net.Put(kMain, Line({Point({0, 0, 0}), Point({10, 0, 0}), Point({20, 0, 0}, "AtTwo", kThird, "two"), Point({30, 0, 0})}));
    Path side = Line({Point({0, 0, 0}), Point({5, 0, 0})});
    side.mergeTo.id = kMain;
    side.mergePoint = 2;
    net.Put(kSide, side);
    net.Put(kThird, Line({Point({0, 0, 0}), Point({0, 0, 7})}));
    const PathRouting routing = net.Routing(kSide);  // (動く物の「道」は枝の道)

    // 枝の終わりで合流: 合流する点 2 (道のり 20) に着き、そのイベントを送り、そのまま進む。
    net.flags["two"] = false;
    PathFollower f = net.Begin(kSide, 10, PathEnd::Stop);
    std::vector<PathArrival> got;
    PathStep moved = StepFollower(f, routing, 0.5f, &got);
    CHECK(f.onPath == kMain && Near(f.distance, 20) && f.atPoint == 2 && moved.hops == 1);
    CHECK(got.size() == 1 && got[0].event == "AtTwo" && got[0].point == 2 && got[0].path == kMain);
    StepFollower(f, routing, 0.5f, &got);
    CHECK(f.onPath == kMain && Near(f.distance, 25));
    moved = StepFollower(f, routing, 1.0f, &got);  // 本線の終わり (合流なし): 止まる
    CHECK(moved.finished && Near(f.distance, 30));

    // 着いた点の枝も見る (前のエンジンは見落とした): 合流してすぐ 3 本目へ。
    net.flags["two"] = true;
    PathFollower g = net.Begin(kSide, 10, PathEnd::Stop);
    moved = StepFollower(g, routing, 0.5f, nullptr);
    CHECK(g.onPath == kThird && Near(g.distance, 0) && moved.hops == 2);

    // 着いた点で待つ: 待ち終えてからイベントと枝。
    net.paths.at(kMain).points[2].wait = 1;
    PathFollower h = net.Begin(kSide, 10, PathEnd::Stop);
    got.clear();
    StepFollower(h, routing, 0.5f, &got);
    CHECK(h.onPath == kMain && Near(h.waitLeft, 1) && got.empty());
    StepFollower(h, routing, 1.0f, &got);
    CHECK(h.onPath == kThird && got.size() == 1 && got[0].event == "AtTwo");
    net.paths.at(kMain).points[2].wait = 0;

    // 合流する点が無い: 近い方の端の点に着いて、知らせる。
    net.paths.at(kSide).mergePoint = 99;
    PathFollower k = net.Begin(kSide, 10, PathEnd::Stop);
    moved = StepFollower(k, routing, 0.5f, nullptr);
    CHECK(k.onPath == kMain && Near(k.distance, 30) && moved.finished && Has(net.told, "99"));
    net.paths.at(kSide).mergePoint = 2;

    // 合流する道が使えない: 「端に着いたら」のとおり。
    net.paths.at(kSide).mergeTo.id = 42;
    PathFollower m = net.Begin(kSide, 10, PathEnd::Stop);
    moved = StepFollower(m, routing, 0.5f, nullptr);
    CHECK(m.onPath == 0 && moved.finished && Near(m.distance, 5));
}

RM_TEST(PathBranch_ZeroLengthCycleStopsTheFollower) {
    constexpr int kA = 1, kB = 2;
    Net net;
    // A の始めの点から B へ、B の始めの点から A へ: 着いてすぐ移り合う (長さの無い輪)。
    net.Put(kA, Line({Point({0, 0, 0}, {}, kB, "go"), Point({10, 0, 0})}));
    net.Put(kB, Line({Point({0, 0, 0}, {}, kA, "go"), Point({0, 0, 10})}));
    net.flags["go"] = true;
    const PathRouting routing = net.Routing(kA);
    PathFollower f = net.Begin(kA, 10, PathEnd::Loop);  // (始めの点は済ませたこと: まず A を進む)
    PathStep moved = StepFollower(f, routing, 0.5f, nullptr);
    CHECK(!moved.stuck && f.playing && Near(f.distance, 5));
    moved = StepFollower(f, routing, 1.0f, nullptr);  // A の終わり → 始めに戻る → 移り合う
    CHECK(moved.stuck && !f.playing && moved.hops > kMaxHopsPerStep);
    moved = StepFollower(f, routing, 1.0f, nullptr);  // 止まったまま
    CHECK(!moved.stuck && moved.hops == 0);

    // 長さのある輪 (枝が元の道の手前に合流する) はよい: 回り続ける。
    Net ring;
    ring.Put(kA, Line({Point({0, 0, 0}), Point({10, 0, 0}, {}, kB, "go"), Point({20, 0, 0})}));
    Path back = Line({Point({10, 0, 0}), Point({10, 0, 5})});
    back.mergeTo.id = kA;
    back.mergePoint = 0;
    ring.Put(kB, back);
    ring.flags["go"] = true;
    const PathRouting ringRouting = ring.Routing(kA);
    PathFollower g = ring.Begin(kA, 10, PathEnd::Stop);
    for (int i = 0; i < 20; ++i) {
        moved = StepFollower(g, ringRouting, 0.4f, nullptr);
        CHECK(!moved.stuck && !moved.finished && g.playing);
    }
}

RM_TEST(PathBranch_ZeroLengthCycleInPlayStopsWithOneMessage) {
    RuntimeRegistry registry;
    Register(registry, path::kPluginId, &path::RegisterRuntime);
    Register(registry, path_x_3d::kPluginId, &path_x_3d::RegisterRuntime);
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<Path>(), &reflect::TypeOf<PathFollower>()});
    const int a = s.Create("A");
    const int b = s.Create("B");
    Add<space3d::Transform>(s, a);
    Add<space3d::Transform>(s, b);
    Add<Path>(s, a) = Line({Point({0, 0, 0}, {}, b, "go"), Point({10, 0, 0})});
    Add<Path>(s, b) = Line({Point({0, 0, 0}, {}, a, "go"), Point({0, 0, 10})});
    const int cart = s.Create("cart");
    Add<space3d::Transform>(s, cart);
    PathFollower& f = Add<PathFollower>(s, cart);
    f = Follower(a, 10, PathEnd::Loop);
    game_production::GlobalStore globals;
    const game_production::GlobalVariable vars[] = {{"go", game_production::GlobalType::Bool, "true"}};
    globals.Reset(vars);
    SystemRunner runner;
    runner.SetSystems(game_production::RegisteredSystems(registry));
    runner.SetRegistry(&registry);
    runner.SetGlobals(&globals);
    std::atomic<int> messages = 0;
    const int sink = log::AddSink([&](const log::Entry& e) {
        if (e.text.find("長さのほとんど無い輪") != std::string::npos) ++messages;
    });
    for (int i = 0; i < 10; ++i) runner.Advance(s, 0.5, 0);
    log::RemoveSink(sink);
    CHECK(messages == 1);
    CHECK(!Get<PathFollower>(s, cart).playing);
    // Play で「道」の始めから。
    CHECK(PathWorldOf(s).Play(s, &registry, cart));
    CHECK(Get<PathFollower>(s, cart).onPath == 0 && Near(Get<PathFollower>(s, cart).distance, 0));
}

RM_TEST(PathBranch_BranchOnALoopPathAndLoopEndGoesBackToTheOwnPath) {
    constexpr int kMain = 1, kSide = 2;
    Net net;
    // 1 周 40 の四角い輪。点 2 (道のり 20) に枝。
    net.Put(kMain, Line({Point({0, 0, 0}), Point({10, 0, 0}), Point({10, 0, 10}, {}, kSide, "s"), Point({0, 0, 10})}, PathShape::Loop));
    net.Put(kSide, Line({Point({10, 0, 10}), Point({20, 0, 10})}));
    net.flags["s"] = true;
    const PathRouting routing = net.Routing(kMain);
    PathFollower f = net.Begin(kMain, 10, PathEnd::Loop);
    StepFollower(f, routing, 2.0f, nullptr);
    CHECK(f.onPath == kSide && Near(f.distance, 0));
    // 枝の終わり (合流なし) の「始めに戻る」: 「道」の始めの点へ。
    PathStep moved = StepFollower(f, routing, 1.5f, nullptr);
    CHECK(f.onPath == 0 && Near(f.distance, 5) && moved.hops == 1 && f.playing);

    // 1 周する所 (点 0) の枝: 「止まる」より先に枝へ移る。
    Net lap;
    lap.Put(kMain, Line({Point({0, 0, 0}, {}, kSide, "s"), Point({10, 0, 0}), Point({10, 0, 10}), Point({0, 0, 10})}, PathShape::Loop));
    lap.Put(kSide, Line({Point({0, 0, 0}), Point({0, 0, -10})}));
    lap.flags["s"] = true;
    const PathRouting lapRouting = lap.Routing(kMain);
    PathFollower g = lap.Begin(kMain, 10, PathEnd::Stop);
    moved = StepFollower(g, lapRouting, 4.5f, nullptr);
    CHECK(!moved.finished && g.playing && g.onPath == kSide && Near(g.distance, 5));
    // 逆に進むときは枝へ行かない (戻りは今いる道をたどる)。
    PathFollower h = lap.Begin(kMain, -10, PathEnd::Loop);
    StepFollower(h, lapRouting, 4.5f, nullptr);
    CHECK(h.onPath == 0 && h.playing);
}

// --- Play の中で: グローバル変数とスクリプトの表の版 2 ---------------------------------------------------

RM_TEST(PathBranch_ScriptTableVersion2SetRouteAndCurrentPath) {
    RuntimeRegistry registry;
    Register(registry, path::kPluginId, &path::RegisterRuntime);
    Register(registry, path_x_3d::kPluginId, &path_x_3d::RegisterRuntime);
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<Path>(), &reflect::TypeOf<PathFollower>()});
    const int rail = s.Create("rail");
    const int side = s.Create("side");
    Add<space3d::Transform>(s, rail);
    Add<space3d::Transform>(s, side);
    Add<Path>(s, rail) = Line({Point({0, 0, 0}), Point({10, 0, 0}, {}, side, "side"), Point({20, 0, 0}), Point({30, 0, 0})});
    Path& sidePath = Add<Path>(s, side);
    sidePath = Line({Point({10, 0, 0}), Point({10, 0, 10}, "SideEnd")});
    sidePath.mergeTo.id = static_cast<uint64_t>(rail);
    sidePath.mergePoint = 2;
    const int cart = s.Create("cart");
    const int cart2 = s.Create("cart2");
    Add<space3d::Transform>(s, cart);
    Add<space3d::Transform>(s, cart2);
    Add<PathFollower>(s, cart) = Follower(rail, 10, PathEnd::Stop);
    Add<PathFollower>(s, cart2) = Follower(rail, 10, PathEnd::Stop);
    Get<PathFollower>(s, cart).facing = PathFacing::Keep;

    // 版 1 も版 2 もある (版 2 は版 1 の表を先頭に持つ: 古いスクリプトも動く)。
    const auto parts = game_production::ScriptApiParts(registry);
    const auto* api1 = static_cast<const RmPathApi*>(game_production::FindScriptApiPart(parts, RM_PART_PATH, RM_PART_PATH_VERSION));
    const auto* api = static_cast<const RmPathApi2*>(game_production::FindScriptApiPart(parts, RM_PART_PATH, RM_PART_PATH_VERSION2));
    CHECK(api1 != nullptr && api != nullptr);
    if (!api1 || !api) return;
    CHECK(api->v1.play == api1->play && api->v1.distance == api1->distance);

    game_production::GlobalStore globals;
    const game_production::GlobalVariable vars[] = {{"side", game_production::GlobalType::Bool, "false"}};
    globals.Reset(vars);
    game_production::ScriptWorld w;
    w.scene = &s;
    w.registry = &registry;
    std::vector<std::string> told;
    w.log = [&](int, std::string_view text) { told.emplace_back(text); };
    SystemRunner runner;
    runner.SetSystems(game_production::RegisteredSystems(registry));
    runner.SetRegistry(&registry);
    runner.SetGlobals(&globals);
    const uint64_t id = static_cast<uint64_t>(cart), id2 = static_cast<uint64_t>(cart2);
    const uint64_t railId = static_cast<uint64_t>(rail), sideId = static_cast<uint64_t>(side);

    CHECK(api->currentPath(&w, id) == railId);
    // スクリプトが枝を決めた物だけ枝へ (変数は off)。
    CHECK(api->setRoute(&w, id, sideId) == 1);
    runner.Advance(s, 1.5, 0);
    CHECK(api->currentPath(&w, id) == sideId && api->currentPath(&w, id2) == railId);
    CHECK(Near(api->v1.distance(&w, id), 5) && Near(api->v1.progress(&w, id), 0.5f));  // (今の道の値)
    CHECK(Near(Get<space3d::Transform>(s, cart).position, {10, 0, 5}));
    CHECK(Near(api->v1.distance(&w, id2), 15));
    // 枝の終わりで合流: 本線の点 2 (道のり 20) へ。点のイベントは枝の道の物から。
    runner.Advance(s, 1.0, 0);
    CHECK(api->currentPath(&w, id) == railId && Near(api->v1.distance(&w, id), 25));
    CHECK(Near(Get<space3d::Transform>(s, cart).position, {25, 0, 0}));
    bool sideEvent = false;
    for (const game_production::SystemEvent& e : runner.Events()) {
        if (e.target == cart && e.name == "SideEnd") sideEvent = e.entity == side && e.number == 1;
    }
    CHECK(sideEvent);
    // 変数を on にすると、決めていない物も枝へ。
    globals.Find("side")->v[0] = 1;
    CHECK(api->v1.setDistance(&w, id2, 0) == 1);
    runner.Advance(s, 1.5, 0);
    CHECK(api->currentPath(&w, id2) == sideId);
    // スクリプトが「今の道のまま」と決めると、on でも今の道のまま (1 回だけ)。
    CHECK(api->v1.setDistance(&w, id, 0) == 1 && api->v1.play(&w, id) == 1 && api->setRoute(&w, id, 0) == 1);
    runner.Advance(s, 1.5, 0);
    CHECK(api->currentPath(&w, id) == railId && Near(api->v1.distance(&w, id), 15));
    // 端で止まった物の Play は「道」の始めから。
    runner.Advance(s, 2.0, 0);
    CHECK(api->v1.playing(&w, id) == 0);
    CHECK(api->v1.play(&w, id) == 1 && api->currentPath(&w, id) == railId && Near(api->v1.distance(&w, id), 0));
    // 使えないもの: 0 と、コンソールに 1 回。
    const size_t before = told.size();
    CHECK(api->setRoute(&w, id, id2) == 0 && told.size() == before + 1);  // 道でない物
    CHECK(api->setRoute(&w, id, id2) == 0 && told.size() == before + 1);
    CHECK(api->setRoute(&w, railId, sideId) == 0);  // 動く物でない
    CHECK(api->currentPath(&w, railId) == 0 && api->currentPath(&w, 999) == 0);
}

// --- エディター: つなぎの破線 (PathEdit) ---------------------------------------------------------------

RM_TEST(PathBranch_EditorLinksAndDashes) {
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<Path>(), &reflect::TypeOf<PathFollower>()});
    const int trunk = s.Create("本線");
    const int side = s.Create("枝");
    const int ring = s.Create("円");
    const int none = s.Create("道でない物");
    Add<Path>(s, trunk) = Line({Point({0, 0, 0}), Point({10, 0, 0}, {}, side), Point({20, 0, 0}, {}, none)});
    Path& sp = Add<Path>(s, side);
    sp = Line({Point({10, 0, 0}), Point({10, 0, 5})});
    sp.mergeTo.id = static_cast<uint64_t>(trunk);
    sp.mergePoint = 2;
    Path& rp = Add<Path>(s, ring);
    rp.shape = PathShape::Circle;
    rp.mergeTo.id = static_cast<uint64_t>(trunk);  // (円は合流しない)

    const std::vector<int> shownTrunk{trunk};
    const std::vector<PathLink> links = PathLinks(s, shownTrunk);
    CHECK(links.size() == 2);
    if (links.size() == 2) {
        CHECK(!links[0].merge && links[0].from == trunk && links[0].fromPoint == 1 && links[0].to == side && links[0].toPoint == 0);
        CHECK(links[1].merge && links[1].from == side && links[1].fromPoint == 1 && links[1].to == trunk && links[1].toPoint == 2);
    }
    CHECK((LinkedPaths(links, shownTrunk) == std::vector<int>{side}));
    const std::vector<int> shownSide{side};
    CHECK(PathLinks(s, shownSide).size() == 2);  // (そこへ来る枝も)
    const std::vector<int> shownRing{ring};
    CHECK(PathLinks(s, shownRing).empty());

    // 止まる所の位置: 点 (無い点は近い方の端)・円は回り始める所。
    const PathLine trunkLine = BakePath(Get<Path>(s, trunk), false);
    CHECK(Near(StopPosition(Get<Path>(s, trunk), trunkLine, 1), {10, 0, 0}) && Near(StopPosition(Get<Path>(s, trunk), trunkLine, 7), {20, 0, 0}));
    const PathLine ringLine = BakePath(rp, false);
    CHECK(Near(StopPosition(rp, ringLine, 0), PathPoseAt(ringLine, 0).position));

    // 破線: 線と同じ長さの隙間。長すぎる線は本数を抑える。
    const auto dashes = DashedLine({0, 0, 0}, {10, 0, 0}, 1);
    CHECK(dashes.size() == 5);
    if (dashes.size() == 5) CHECK(Near(dashes[1].first, {2, 0, 0}) && Near(dashes[1].second, {3, 0, 0}));
    CHECK(DashedLine({0, 0, 0}, {10, 0, 0}, 0).empty() && DashedLine({1, 1, 1}, {1, 1, 1}, 1).empty());
    CHECK(DashedLine({0, 0, 0}, {100000, 0, 0}, 1).size() <= 256);
}
