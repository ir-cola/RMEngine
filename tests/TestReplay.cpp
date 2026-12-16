// リプレイ (plugins/rm_engine/game_production/runtime/Replay.h、docs/REPLAY.md) と、ゴースト (Ghost.h) と、
// スクリプトの乱数の流れ (Random.h) のテスト。
//   - ファイルの形: 入力・マウス・打った文字・ハッシュ・裏読みの記録が、書いて読んでそのまま戻る
//   - シーンの裏読みの門: 再生では記録のフレームまで「読んでいる」、そのフレームで読めていなければ待つ
//   - 決定性: 物理 (Jolt) と乱数のあるシーンを、ばらばらのフレームの秒数で記録 → 再生して同じ位置になる。
//     入力を 1 つ変えると、ずれを見つけて知らせる
//   - ゴースト: 間を補う・角度は近い向きで・ファイルの形・名前

#include "Test.h"

#include "base/Json.h"
#include "rm_engine/game_production/runtime/Ghost.h"
#include "rm_engine/game_production/runtime/Random.h"
#include "rm_engine/game_production/runtime/Replay.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <cmath>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_production;

namespace {

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }

bool SameFrame(const ReplayFrame& a, const ReplayFrame& b) {
    return a.dt == b.dt && a.before == b.before && a.now == b.now && a.pointer == b.pointer && a.lockedDelta == b.lockedDelta &&
           a.screen == b.screen && a.pointerDown == b.pointerDown && a.pointerUp == b.pointerUp && a.typed.chars == b.typed.chars &&
           a.typed.imeResult == b.typed.imeResult && a.typed.imeComposition == b.typed.imeComposition &&
           a.typed.imeCursor == b.typed.imeCursor && a.typed.keys.size() == b.typed.keys.size();
}

ReplayFile RoundTrip(const ReplayFile& f) {
    const std::string text = json::Write(ReplayToJson(f), false);
    const auto doc = json::Parse(text);
    std::string why;
    auto back = doc ? ReplayFromJson(*doc, &why) : std::nullopt;
    CHECK(back.has_value());
    return back ? *back : ReplayFile{};
}

}  // namespace

// --- ファイルの形 ---------------------------------------------------------------------------------

RM_TEST(Replay_Json_RoundTrip) {
    ReplayFile f;
    f.scene = "0123abcd";
    f.sceneName = "ステージ 1";
    f.engine = "0.0.151";
    f.created = "2026-12-11 14:03";
    f.seed = 0xFEDCBA9876543210ull;  // (64 ビット全部: double を通ると欠ける)
    f.start = 0x8000000000000001ull;
    InputFrame prev;
    for (int i = 0; i < 6; ++i) {
        ReplayFrame r;
        r.dt = 1.0 / 60.0 + i * 0.0013;
        r.before = prev;
        r.now = prev;
        if (i == 1) r.now.keys[0x20] = 1;                    // スペースを押した
        if (i == 2) r.now.pad[3] = -0.37f;                    // スティック
        if (i == 3) r.now.pads[1][5] = 0.25f, r.now.padConnected[1] = 1, r.now.padKind[1] = PadKind{};
        if (i == 4) r.now.wheel = 2;
        if (i == 5) r.before.keys[0x41] = 1;                  // (前のフレームと違う before: 一時停止からの再開)
        r.pointer = i == 2 ? std::nullopt : std::optional<Vec2>(Vec2{10.5f + i, 20.25f});
        if (i == 3) r.lockedDelta = Vec2{-1.5f, 3};
        r.screen = i >= 4 ? Vec2{1920, 1080} : Vec2{1280, 720};
        r.pointerDown = i == 1;
        r.pointerUp = i == 2;
        if (i == 4) {
            r.typed.chars = L"あa";
            r.typed.keys.push_back({ui::Key::Enter, true, false, true});
            r.typed.imeResult = L"漢字";
        }
        r.typed.imeComposition = i == 3 ? L"かん" : L"";
        r.typed.imeCursor = i == 3 ? 2 : 0;
        prev = r.now;
        f.frames.push_back(r);
    }
    f.checks.push_back({0, 0xFFFFFFFFFFFFFFFFull, {{1, 0x12345678u}, {7, 0xFFFFFFFFu}}});
    f.checks.push_back({4, 42, {{7, 0}}});
    f.loads.push_back({3, 2, true});
    f.loads.push_back({5, 1, false});

    const ReplayFile back = RoundTrip(f);
    CHECK(back.scene == f.scene && back.sceneName == f.sceneName && back.engine == f.engine && back.created == f.created);
    CHECK(back.seed == f.seed && back.start == f.start);
    CHECK(back.frames.size() == f.frames.size());
    for (size_t i = 0; i < std::min(back.frames.size(), f.frames.size()); ++i) CHECK(SameFrame(back.frames[i], f.frames[i]));
    CHECK(back.frames.size() == 6 && back.frames[4].typed.keys.size() == 1 && back.frames[4].typed.keys[0].key == ui::Key::Enter &&
          back.frames[4].typed.keys[0].ctrl && back.frames[4].typed.keys[0].alt && !back.frames[4].typed.keys[0].shift);
    CHECK(back.checks.size() == 2 && back.checks[0].total == f.checks[0].total && back.checks[0].each == f.checks[0].each &&
          back.checks[1].each == f.checks[1].each);
    CHECK(back.loads.size() == 2 && back.loads[1].frame == 5 && back.loads[1].index == 1 && !back.loads[1].ok);
    CHECK(Near(static_cast<float>(back.Seconds()), static_cast<float>(f.Seconds())));
}

RM_TEST(Replay_Json_RefusesOtherFiles) {
    std::string why;
    CHECK(!ReplayFromJson(*json::Parse(R"({"kind":"rm_engine.ghost","format":1})"), &why) && !why.empty());
    CHECK(!ReplayFromJson(*json::Parse(R"({"kind":"rm_engine.replay","format":99})"), &why) && !why.empty());
    // 知らないキーは気にしない (後の版が足した物)・空の記録も読める。
    const auto ok = ReplayFromJson(*json::Parse(R"({"kind":"rm_engine.replay","format":1,"later":[1,2]})"), &why);
    CHECK(ok && ok->frames.empty());
}

// --- シーンの裏読みの門 -----------------------------------------------------------------------------

RM_TEST(Replay_Loads_RecordThenHoldUntilTheSameFrame) {
    // 記録: フレーム 2 で頼み、フレーム 5 で読み終わったと見えた。
    ReplayLoads rec;
    rec.StartRecording();
    for (uint64_t f = 0; f < 8; ++f) {
        rec.SetFrame(f);
        const SceneReady actual = f < 2 ? SceneReady::None : f < 5 ? SceneReady::Waiting : SceneReady::Ready;
        CHECK(rec.Gate(3, actual) == actual);  // (記録は本当の様子のまま)
    }
    CHECK(rec.Recorded().size() == 1 && rec.Recorded()[0].frame == 5 && rec.Recorded()[0].index == 3 && rec.Recorded()[0].ok);

    // 再生 1: 裏が速く、フレーム 3 で読めた → フレーム 5 までは「読んでいる」と見せる。
    ReplayLoads fast;
    fast.StartPlaying(rec.Recorded());
    for (uint64_t f = 0; f < 8; ++f) {
        fast.SetFrame(f);
        const SceneReady actual = f < 2 ? SceneReady::None : f < 3 ? SceneReady::Waiting : SceneReady::Ready;
        CHECK(!fast.MustWait(f, [&](size_t) { return actual; }));
        CHECK(fast.Peek(3, actual) == (f >= 3 && f < 5 ? SceneReady::Waiting : actual));
        const SceneReady seen = fast.Gate(3, actual);
        CHECK(seen == (f >= 3 && f < 5 ? SceneReady::Waiting : actual));
    }

    // 再生 2: 裏が遅い → フレーム 5 の前で待つ (読めてから進む)。
    ReplayLoads slow;
    slow.StartPlaying(rec.Recorded());
    slow.SetFrame(4);
    CHECK(!slow.MustWait(4, [](size_t) { return SceneReady::Waiting; }));
    CHECK(slow.MustWait(5, [](size_t) { return SceneReady::Waiting; }));
    CHECK(!slow.MustWait(5, [](size_t) { return SceneReady::Ready; }));
    slow.SetFrame(5);
    CHECK(slow.Gate(3, SceneReady::Ready) == SceneReady::Ready);
    CHECK(!slow.MustWait(6, [](size_t) { return SceneReady::Waiting; }));  // (もう見せた: 待たない)
}

// --- 決定性: 物理と乱数のあるシーン -------------------------------------------------------------------

namespace {

const reflect::TypeDesc& T3() { return reflect::TypeOf<space3d::Transform>(); }

// テストの「ゲーム」: 床の上に箱を 1 つ置き、スペースを押したフレームに、乱数の位置へ箱を 1 つ落とす。
struct Sim {
    Scene scene;
    SystemRunner runner;
    RandomStream random;
    std::vector<std::string> placement{T3().name};

    Sim() {
        scene.SetComponentTypes({&T3(), &reflect::TypeOf<physics::Rigidbody>(), &reflect::TypeOf<physics::Collider>()});
        scene.SetSettingTypes({&reflect::TypeOf<physics::PhysicsSettings>()});
        static const SystemInfo kPhysics{"物理", SystemPhase::Fixed, 0, &physics::RunPhysics};
        static const SystemInfo* const kList[] = {&kPhysics};
        runner.SetSystems(kList);
        const int floor = Box("floor", {0, -0.5f, 0}, {20, 1, 20}, false);
        (void)floor;
        Box("first", {0, 3, 0}, {1, 1, 1}, true);
    }
    int Box(const char* name, Vec3 at, Vec3 size, bool moves) {
        const int id = scene.Create(name);
        scene.AddComponent(id, T3());
        static_cast<space3d::Transform*>(scene.Find(id)->FindComponent(T3().name)->value.Get())->position = at;
        scene.AddComponent(id, reflect::TypeOf<physics::Collider>());
        static_cast<physics::Collider*>(scene.Find(id)->FindComponent(reflect::TypeOf<physics::Collider>().name)->value.Get())->size = size;
        if (moves) scene.AddComponent(id, reflect::TypeOf<physics::Rigidbody>());
        return id;
    }
    // ゲームの 1 フレーム (ホストの AdvancePlay と同じ並び: 入力 → ゲームの処理 → 固定の刻み)。
    void Frame(const ReplayFrame& in) {
        if (in.now.keys[0x20] && !in.before.keys[0x20]) {
            const float x = static_cast<float>(random.Next() % 1000) / 250.f - 2.f;
            const float z = static_cast<float>(random.Next() % 1000) / 250.f - 2.f;
            Box("dropped", {x, 4, z}, {0.5f, 0.5f, 0.5f}, true);
        }
        runner.Advance(scene, in.dt, 1.f / 60.f);
    }
};

// ばらばらのフレームの秒数 (遅い PC・速い PC) と、ときどきスペースを押す入力。
std::vector<ReplayFrame> MakeInput(int frames, unsigned seed) {
    std::mt19937 gen(seed);
    std::uniform_real_distribution<double> dt(1.0 / 240.0, 1.0 / 20.0);
    std::vector<ReplayFrame> out;
    InputFrame prev;
    for (int i = 0; i < frames; ++i) {
        ReplayFrame f;
        f.dt = dt(gen);
        f.before = prev;
        f.now.keys[0x20] = (i % 23) < 3 ? 1 : 0;
        prev = f.now;
        out.push_back(f);
    }
    return out;
}

// 記録 (ファイルの形を通す) して、同じ記録で再生する。change: 再生で、そのフレームの入力を変える (-1: 変えない)。
struct Played {
    WorldPrint recorded, replayed;
    std::vector<std::string> told;
};
Played RecordAndPlay(int changeFrame) {
    Played out;
    const std::vector<ReplayFrame> input = MakeInput(240, 11);
    ReplayFile file;
    {
        Sim sim;
        file.seed = 0x1234;
        sim.random.Seed(file.seed);
        ReplayRun rec;
        rec.StartRecording(file);
        for (ReplayFrame in : input) {
            CHECK(rec.BeginFrame(in));
            sim.Frame(in);
            rec.NoteInput(in.before, in.now);
            CHECK(!rec.EndFrame(sim.scene, sim.placement));
        }
        file = rec.Finish();
        out.recorded = PrintWorld(sim.scene, sim.placement);
    }
    CHECK(file.frames.size() == input.size() && file.checks.size() >= 2);
    file = RoundTrip(file);
    {
        Sim sim;
        sim.random.Seed(file.seed);
        ReplayRun play;
        play.StartPlaying(file);
        for (int i = 0;; ++i) {
            ReplayFrame in;
            in.dt = 0.5;  // (本当のフレームの秒数は使わない)
            if (!play.BeginFrame(in)) break;
            if (i == changeFrame) in.now.keys[0x20] = in.now.keys[0x20] ? 0 : 1;
            sim.Frame(in);
            if (auto told = play.EndFrame(sim.scene, sim.placement)) out.told.push_back(*told);
        }
        CHECK(play.Frame() == input.size());
        out.replayed = PrintWorld(sim.scene, sim.placement);
    }
    return out;
}

}  // namespace

RM_TEST(Replay_Determinism_PhysicsAndRandom_SamePlaceAfterReplay) {
    const Played p = RecordAndPlay(-1);
    CHECK(p.told.empty());
    CHECK(p.recorded.total == p.replayed.total);
    CHECK(p.recorded.each.size() > 3);  // (箱を落とした)
    CHECK(p.recorded.each == p.replayed.each);
}

RM_TEST(Replay_Determinism_ChangedInputIsFoundAndNamed) {
    const Played p = RecordAndPlay(30);  // (30 フレーム目にスペースを押さなかったことにする → 箱の数が変わる)
    CHECK(p.told.size() == 1);  // (最初の 1 回だけ知らせる)
    CHECK(!p.told.empty() && p.told[0].find("dropped") != std::string::npos);
    CHECK(p.recorded.total != p.replayed.total);
}

// --- 乱数の流れ ------------------------------------------------------------------------------------

RM_TEST(Replay_RandomStream_SameSeedSameNumbers) {
    RandomStream a, b;
    a.Seed(99);
    b.Seed(99);
    for (int i = 0; i < 100; ++i) CHECK(a.Next() == b.Next());
    b.Seed(100);
    CHECK(a.Next() != b.Next());
    a.Seed(0);  // (0 も使える: 止まらない)
    CHECK(a.Next() != 0 && a.Next() != a.Next());
    CHECK(NewRandomSeed() != NewRandomSeed());  // (Play ごとに違う)
}

// --- ゴースト ---------------------------------------------------------------------------------------

RM_TEST(Ghost_Sample_MixesBetweenSamples) {
    GhostTrack t;
    t.rate = 10;
    t.samples = {GhostPose{{0, 0, 0}, {0, 170, 0}, {1, 1, 1}}, GhostPose{{1, 2, 0}, {0, -170, 0}, {2, 2, 2}},
                 GhostPose{{3, 2, 0}, {0, -170, 0}, {2, 2, 2}}};
    t.length = 0.25f;  // (最後の物は 0.25 秒: 0.1 秒の刻みではない)
    const GhostPose half = SampleGhost(t, 0.05f);
    CHECK(Near(half.position.x, 0.5f) && Near(half.position.y, 1) && Near(half.scale.x, 1.5f));
    // 170° → -170°: 近い向き (180° を通る) で補う。340° 回ったりしない。
    CHECK(Near(std::fabs(half.rotation.y), 180, 1e-3f));
    const GhostPose late = SampleGhost(t, 0.175f);  // 0.1 と 0.25 の真ん中
    CHECK(Near(late.position.x, 2));
    CHECK(SampleGhost(t, -1) == t.samples.front());  // (前: 最初)
    CHECK(SampleGhost(t, 9) == t.samples.back());    // (後: 最後)
    CHECK(SampleGhost(GhostTrack{}, 1) == GhostPose{});
}

RM_TEST(Ghost_Json_RoundTripAndNames) {
    GhostTrack t;
    t.rate = 30;
    t.length = 1.234f;
    t.samples = {GhostPose{{1.5f, -2, 3}, {10, 20, 30}, {1, 2, 3}}, GhostPose{{0.1f, 0.2f, 0.3f}, {0, 0, 0}, {1, 1, 1}}};
    const auto doc = json::Parse(json::Write(GhostToJson(t), false));
    std::string why;
    const auto back = doc ? GhostFromJson(*doc, &why) : std::nullopt;
    CHECK(back && back->rate == t.rate && back->length == t.length && back->samples == t.samples);
    CHECK(!GhostFromJson(*json::Parse(R"({"kind":"rm_engine.replay"})"), &why));
    CHECK(GhostNameOk("best_lap-1") && !GhostNameOk("") && !GhostNameOk("../x") && !GhostNameOk("a b"));
    CHECK(GhostFile(L"C:/saves", "best").filename() == L"ghost_best.json");
}
