// 物の Tween (docs/TWEEN.md) のテスト: 純粋な計算 (TweenMath: 進み・待つ・繰り返す・往復・差・終わり)、
// 3D の物が行き先に着いて TweenDone が出る (システム「Tween」・スクリプトの表)、部品「動き」、2D の物、
// 剛体が動かす間だけキネマティックになり上の物を運ぶ (Tween × 物理)、キャラクターは動かさない。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/editor/ScriptBuild.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/physics/runtime/Register.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/tween/runtime/Id.h"
#include "rm_engine/tween/runtime/Motion.h"
#include "rm_engine/tween/runtime/Register.h"
#include "rm_engine/tween/runtime/TweenMath.h"
#include "rm_engine/tween/runtime/TweenWorld.h"
#include "rm_engine/tween/runtime/sdk/RMTweenAbi.h"
#include "rm_engine/tween_x_2d/runtime/Id.h"
#include "rm_engine/tween_x_2d/runtime/Register.h"
#include "rm_engine/tween_x_3d/runtime/Id.h"
#include "rm_engine/tween_x_3d/runtime/Register.h"
#include "rm_engine/tween_x_physics/runtime/Id.h"
#include "rm_engine/tween_x_physics/runtime/Register.h"

#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::tween;
using game_production::Scene;
using game_production::SystemRunner;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }

TweenTiming Timing(float seconds, EaseCurve ease, float delay = 0, TweenLoop loop = TweenLoop::Once, int count = 0) {
    return {seconds, ease, delay, loop, count};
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

// プラグインのランタイムの部分を、ローダーと同じように (それぞれのプラグインとして) 登録する。
void Register(RuntimeRegistry& r, const PluginIdLiteral& id, void (*fn)(RuntimeRegistry&)) {
    r.BeginPlugin(id.Id());
    fn(r);
    r.EndPlugin();
}

void Runner(SystemRunner& runner, const RuntimeRegistry& registry) {
    const auto systems = game_production::RegisteredSystems(registry);
    runner.SetSystems(systems);
    runner.SetRegistry(&registry);
}

TweenRequest Ask(int entity, TweenChannel channel, TweenValue value, float seconds, EaseCurve ease = EaseCurve::Linear, bool relative = false) {
    TweenRequest r;
    r.entity = entity;
    r.channel = channel;
    r.value = value;
    r.relative = relative;
    r.timing = Timing(seconds, ease);
    return r;
}

}  // namespace

// --- 純粋な計算 --------------------------------------------------------------------------------

RM_TEST(Tween_MathOnceAndDelay) {
    // 1 回・一定: 半分で 0.5、終わりで 1 (終わった)。
    TweenSample s = SampleTween(Timing(1, EaseCurve::Linear), 0.5);
    CHECK(s.started && !s.finished && Near(s.amount, 0.5f));
    s = SampleTween(Timing(1, EaseCurve::Linear), 1.0);
    CHECK(s.finished && Near(s.amount, 1));
    s = SampleTween(Timing(1, EaseCurve::Linear), 7.0);  // 過ぎても 1
    CHECK(s.finished && Near(s.amount, 1));
    // 曲線は base/Ease.h のもの (UI と同じ式)。
    CHECK(Near(SampleTween(Timing(2, EaseCurve::Out), 1.0).amount, Eased(EaseCurve::Out, 0.5f)));
    CHECK(Near(SampleTween(Timing(1, EaseCurve::Back), 0.8).amount, Eased(EaseCurve::Back, 0.8f)));
    // 待つ: その間は始まっていない (始めの値も読まない)。待ち終わってから数える。
    s = SampleTween(Timing(1, EaseCurve::Linear, 0.5f), 0.4);
    CHECK(!s.started && !s.finished && s.amount == 0);
    s = SampleTween(Timing(1, EaseCurve::Linear, 0.5f), 1.0);
    CHECK(s.started && Near(s.amount, 0.5f));
    CHECK(SampleTween(Timing(1, EaseCurve::Linear, 0.5f), 1.5).finished);
    // 0 秒・負の秒: 頼んだその場で終わり。数でない待つ・時間は 0 / 始まらない。
    CHECK(SampleTween(Timing(0, EaseCurve::Out), 0).finished && Near(SampleTween(Timing(0, EaseCurve::Out), 0).amount, 1));
    CHECK(SampleTween(Timing(-3, EaseCurve::Out), 0).finished);
    CHECK(SampleTween(Timing(1, EaseCurve::Linear, std::numeric_limits<float>::quiet_NaN()), 0.25).started);
    CHECK(!SampleTween(Timing(1, EaseCurve::Linear), std::numeric_limits<double>::quiet_NaN()).started);
}

RM_TEST(Tween_MathRepeatAndPingPong) {
    // 繰り返す (2 回): 1.25 秒で 2 回目の 1/4。2 秒で終わり (1)。
    TweenSample s = SampleTween(Timing(1, EaseCurve::Linear, 0, TweenLoop::Repeat, 2), 1.25);
    CHECK(!s.finished && Near(s.amount, 0.25f));
    s = SampleTween(Timing(1, EaseCurve::Linear, 0, TweenLoop::Repeat, 2), 2.0);
    CHECK(s.finished && Near(s.amount, 1));
    // 回数 0: ずっと。
    s = SampleTween(Timing(1, EaseCurve::Linear, 0, TweenLoop::Repeat, 0), 1000.25);
    CHECK(!s.finished && Near(s.amount, 0.25f, 1e-2f));
    // 往復 (1 回 = 行って戻る): 行きは 0 → 1、帰りは同じ曲線を逆に。2 秒で始めの所 (0) で終わる。
    const TweenTiming pp = Timing(1, EaseCurve::Linear, 0, TweenLoop::PingPong, 1);
    CHECK(Near(SampleTween(pp, 0.5).amount, 0.5f) && Near(SampleTween(pp, 1.25).amount, 0.75f) && Near(SampleTween(pp, 1.75).amount, 0.25f));
    CHECK(!SampleTween(pp, 1.9).finished);
    s = SampleTween(pp, 2.0);
    CHECK(s.finished && Near(s.amount, 0));
    // 帰りは曲線を逆から: ゆっくり始まる (In) の行きの 0.25 秒前の所。
    const TweenTiming in = Timing(1, EaseCurve::In, 0, TweenLoop::PingPong, 0);
    CHECK(Near(SampleTween(in, 1.25).amount, Eased(EaseCurve::In, 0.75f)));
    CHECK(!SampleTween(in, 99.5).finished);  // 回数 0: ずっと
    // 0 秒の往復: すぐ終わって始めの所。
    CHECK(SampleTween(Timing(0, EaseCurve::Out, 0, TweenLoop::PingPong), 0).finished && SampleTween(Timing(0, EaseCurve::Out, 0, TweenLoop::PingPong), 0).amount == 0);
}

RM_TEST(Tween_MathGoalMixAndMotion) {
    const TweenValue from{{1, 2, 3, 0.5f}};
    const TweenValue value{{10, 10, 10, 0.2f}};
    CHECK((TweenGoal(from, value, kAllParts, false) == TweenValue{{10, 10, 10, 0.2f}}));  // ここへ
    const TweenValue by = TweenGoal(from, value, kAllParts, true);                        // 今から足す
    CHECK(Near(by.v[0], 11) && Near(by.v[1], 12) && Near(by.v[2], 13) && Near(by.v[3], 0.7f));
    CHECK((TweenGoal(from, value, 1u << 3, false) == TweenValue{{1, 2, 3, 0.2f}}));  // 透明度だけ (FadeTo)
    const TweenValue mid = TweenMix(from, TweenValue{{3, 2, 1, 1}}, 0.5f);
    CHECK(Near(mid.v[0], 2) && Near(mid.v[1], 2) && Near(mid.v[2], 2) && Near(mid.v[3], 0.75f));
    CHECK(Near(TweenMix(from, TweenValue{{3, 2, 1, 1}}, 1.1f).v[0], 3.2f));  // (Back の曲線は 1 を超える: そのまま行き過ぎる)

    // 部品「動き」は同じ頼みになる。
    Motion m;
    m.what = MotionWhat::Rotation;
    m.how = MotionHow::By;
    m.value = {0, 360, 0};
    m.seconds = 2;
    m.ease = TweenEase::Linear;
    m.delay = 0.5f;
    m.loop = TweenLoop::Repeat;
    m.count = 3;
    TweenRequest r = RequestOf(m, 9);
    CHECK(r.entity == 9 && r.channel == TweenChannel::Rotation && r.relative && r.mask == 0x7 && Near(r.value.v[1], 360));
    CHECK(r.timing.seconds == 2 && r.timing.ease == EaseCurve::Linear && r.timing.delay == 0.5f && r.timing.loop == TweenLoop::Repeat && r.timing.count == 3);
    m.what = MotionWhat::Color;
    m.how = MotionHow::To;
    m.color = {1, 0, 0, 0.5f};
    r = RequestOf(m, 9);
    CHECK(r.channel == TweenChannel::Color && !r.relative && r.mask == kAllParts && Near(r.value.v[0], 1) && Near(r.value.v[3], 0.5f));
    CHECK(std::string(ChannelName(TweenChannel::Position)) == "move" && std::string(ChannelName(TweenChannel::Color)) == "color");
}

// --- 3D の物 (シーン・システム・スクリプトの表) ------------------------------------------------

RM_TEST(Tween_3DEntityReachesItsTargetAndSendsTweenDone) {
    RuntimeRegistry registry;
    Register(registry, tween::kPluginId, &tween::RegisterRuntime);
    Register(registry, tween_x_3d::kPluginId, &tween_x_3d::RegisterRuntime);
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::MeshRenderer>(), &reflect::TypeOf<Motion>()},
                        {&reflect::TypeOf<Motion>()});
    const int door = s.Create("door");
    Add<space3d::Transform>(s, door);
    const int empty = s.Create("empty");  // Transform が無い: 動かせない
    SystemRunner runner;
    Runner(runner, registry);
    CHECK(runner.Systems().size() == 1);

    TweenWorld& world = TweenWorldOf(s);
    TweenRequest move = Ask(door, TweenChannel::Position, {{0, 3, 0, 0}}, 1);
    move.id = 7;
    CHECK(world.Start(s, &registry, move));
    std::string why;
    CHECK(!world.Start(s, &registry, Ask(empty, TweenChannel::Position, {{1, 1, 1, 0}}, 1), &why) && !why.empty());
    CHECK(!world.Start(s, &registry, Ask(door, TweenChannel::Color, {{1, 0, 0, 1}}, 1), &why));  // メッシュが無い: 色は無い
    // 回転は別のつまみ: 続く (ずっと繰り返す)。
    TweenRequest spin = Ask(door, TweenChannel::Rotation, {{0, 360, 0, 0}}, 2, EaseCurve::Linear, true);
    spin.timing.loop = TweenLoop::Repeat;
    CHECK(world.Start(s, &registry, spin));

    runner.Advance(s, 0.5, 0);
    const space3d::Transform& t = Get<space3d::Transform>(s, door);
    CHECK(Near(t.position.y, 1.5f) && Near(t.rotation.y, 90) && world.Playing(door) && runner.Events().empty());
    runner.Advance(s, 0.6, 0);
    CHECK(Near(t.position.y, 3) && Near(t.position.x, 0));  // 着いた (行き過ぎない)
    CHECK(runner.Events().size() == 1);
    if (runner.Events().size() == 1) {
        const game_production::SystemEvent& e = runner.Events()[0];
        CHECK(e.target == door && e.name == kTweenDoneEvent && e.text == "move" && e.number == 7);
        // ホストはそれをスクリプトの OnEvent へ (送り手はエンジン・その物だけ)。
        game_production::ScriptWorld w;
        game_production::QueueSystemEvents(w, runner.Events());
        CHECK(w.events.size() == 1 && w.events[0].name == "TweenDone" && w.events[0].scope == 1 && w.events[0].target == door);
    }
    CHECK(world.Playing(door) && world.Count() == 1);  // 回転はまだ
    // 同じつまみに頼み直す: 前のものはそこで止まって替わる (TweenDone は出ない)。
    CHECK(world.Start(s, &registry, Ask(door, TweenChannel::Rotation, {{0, 0, 0, 0}}, 1)));
    CHECK(world.Count() == 1);
    runner.Advance(s, 1.0, 0);
    CHECK(Near(t.rotation.y, 0, 1e-2f) && runner.Events().size() == 1 && runner.Events()[0].text == "rotate");
    CHECK(!world.Playing(door));
    // 止める: その場で止まる。
    CHECK(world.Start(s, &registry, Ask(door, TweenChannel::Position, {{0, 0, 0, 0}}, 1)));
    runner.Advance(s, 0.25, 0);
    CHECK(world.Stop(door) == 1 && !world.Playing(door));
    runner.Advance(s, 1.0, 0);
    CHECK(Near(t.position.y, 2.25f) && runner.Events().empty());
    // 物を消すと、その Tween も消える。
    CHECK(world.Start(s, &registry, Ask(door, TweenChannel::Scale, {{2, 2, 2, 0}}, 1)));
    const int ids[] = {door};
    s.Delete(ids);
    runner.Advance(s, 0.1, 0);
    CHECK(world.Count() == 0);
}

RM_TEST(Tween_ScriptTableFadesTheMeshColor) {
    RuntimeRegistry registry;
    Register(registry, tween::kPluginId, &tween::RegisterRuntime);
    Register(registry, tween_x_3d::kPluginId, &tween_x_3d::RegisterRuntime);
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::MeshRenderer>()});
    const int ghost = s.Create("ghost");
    Add<space3d::Transform>(s, ghost);
    game_x_3d::MeshRenderer& mesh = Add<game_x_3d::MeshRenderer>(s, ghost);
    mesh.color = {0.2f, 0.4f, 0.6f, 1};
    CHECK(game_x_3d::MeshShown(mesh));
    // スクリプトの表 (RMTween.h が使うもの)。
    const auto parts = game_production::ScriptApiParts(registry);
    const auto* api = static_cast<const RmTweenApi*>(game_production::FindScriptApiPart(parts, RM_PART_TWEEN, RM_PART_TWEEN_VERSION));
    CHECK(api != nullptr);
    if (!api) return;
    game_production::ScriptWorld w;
    w.scene = &s;
    w.registry = &registry;
    std::vector<std::string> told;
    w.log = [&](int, std::string_view text) { told.emplace_back(text); };
    const float fade[4] = {0, 0, 0, 0};
    CHECK(api->start(&w, static_cast<uint64_t>(ghost), RM_TWEEN_COLOR, fade, 8, 0, 1.0f, 0, 0.5f, 0, 0, 3) == 1);  // FadeTo(0)、待つ 0.5 秒
    CHECK(api->playing(&w, static_cast<uint64_t>(ghost)) == 1);
    SystemRunner runner;
    Runner(runner, registry);
    runner.Advance(s, 0.5, 0);  // 待っているだけ
    CHECK(Near(mesh.color.a, 1));
    runner.Advance(s, 0.5, 0);
    CHECK(Near(mesh.color.a, 0.5f) && Near(mesh.color.r, 0.2f) && Near(mesh.color.b, 0.6f));  // 透明度だけ
    runner.Advance(s, 0.5, 0);
    CHECK(Near(mesh.color.a, 0) && !game_x_3d::MeshShown(mesh));  // 0: 描かない
    CHECK(runner.Events().size() == 1 && runner.Events()[0].text == "color" && runner.Events()[0].number == 3);
    CHECK(api->playing(&w, static_cast<uint64_t>(ghost)) == 0);
    // 描く色はメッシュの色を掛けたもの (書き出したゲーム・ゲームビュー・シーンビューで同じ)。
    const Color tinted = game_x_3d::Tinted(game_x_3d::kPlainShapeColor, {0.5f, 1, 1, 0.5f});
    CHECK(Near(tinted.r, game_x_3d::kPlainShapeColor.r * 0.5f) && Near(tinted.g, game_x_3d::kPlainShapeColor.g) && Near(tinted.a, 0.5f));
    // 動かせない物 (無い物・違うつまみ): 0 と、コンソールに 1 回だけ。
    const float to[4] = {1, 1, 1, 0};
    CHECK(api->start(&w, 999, RM_TWEEN_POSITION, to, 7, 0, 1, 2, 0, 0, 0, 0) == 0);
    CHECK(api->start(&w, 0, RM_TWEEN_POSITION, to, 7, 0, 1, 2, 0, 0, 0, 0) == 0);
    CHECK(api->start(&w, static_cast<uint64_t>(ghost), 9, to, 7, 0, 1, 2, 0, 0, 0, 0) == 0);
    const size_t before = told.size();
    CHECK(api->start(&w, 999, RM_TWEEN_POSITION, to, 7, 0, 1, 2, 0, 0, 0, 0) == 0);
    CHECK(told.size() == before && !told.empty());
    CHECK(api->stop(&w, static_cast<uint64_t>(ghost)) == 0 && api->play(&w, static_cast<uint64_t>(ghost)) == 0);
}

RM_TEST(Tween_MotionComponentStartsOnPlayOrFromTheScript) {
    RuntimeRegistry registry;
    Register(registry, tween::kPluginId, &tween::RegisterRuntime);
    Register(registry, tween_x_3d::kPluginId, &tween_x_3d::RegisterRuntime);
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<Motion>()}, {&reflect::TypeOf<Motion>()});
    const int coin = s.Create("coin");
    Add<space3d::Transform>(s, coin).position = {0, 1, 0};
    // 浮き沈み (今から +0.5 を往復) + 回る (2 つ目の部品)。
    s.AddComponent(coin, reflect::TypeOf<Motion>());
    s.AddComponent(coin, reflect::TypeOf<Motion>());
    Motion& bob = *static_cast<Motion*>(s.Find(coin)->FindComponent(reflect::TypeOf<Motion>().name, 0)->value.Get());
    bob.value = {0, 0.5f, 0};
    bob.seconds = 1;
    bob.ease = TweenEase::Linear;
    Motion& turn = *static_cast<Motion*>(s.Find(coin)->FindComponent(reflect::TypeOf<Motion>().name, 1)->value.Get());
    turn.what = MotionWhat::Rotation;
    turn.value = {0, 360, 0};
    turn.seconds = 4;
    turn.ease = TweenEase::Linear;
    turn.loop = TweenLoop::Repeat;
    // Play で始めない物: スクリプトの rm::Tween::Play で。
    const int lift = s.Create("lift");
    Add<space3d::Transform>(s, lift);
    Motion& up = Add<Motion>(s, lift);
    up.how = MotionHow::To;
    up.value = {0, 2, 0};
    up.seconds = 1;
    up.ease = TweenEase::Linear;
    up.loop = TweenLoop::Once;
    up.playOnStart = false;

    SystemRunner runner;
    Runner(runner, registry);
    runner.Advance(s, 0.5, 0);
    const space3d::Transform& c = Get<space3d::Transform>(s, coin);
    CHECK(Near(c.position.y, 1.25f) && Near(c.rotation.y, 45));
    runner.Advance(s, 1.0, 0);  // 1.5 秒: 帰りの半分
    CHECK(Near(c.position.y, 1.25f) && Near(c.rotation.y, 135));
    runner.Advance(s, 0.5, 0);  // 2 秒: 戻った (回数 0: まだ続く)
    CHECK(Near(c.position.y, 1.0f) && TweenWorldOf(s).Playing(coin));
    CHECK(Near(Get<space3d::Transform>(s, lift).position.y, 0) && !TweenWorldOf(s).Playing(lift));
    CHECK(TweenWorldOf(s).PlayMotions(s, &registry, lift) == 1);
    runner.Advance(s, 1.0, 0);
    CHECK(Near(Get<space3d::Transform>(s, lift).position.y, 2) && !TweenWorldOf(s).Playing(lift));
    CHECK(runner.Events().size() == 1 && runner.Events()[0].target == lift && runner.Events()[0].number == 0);
    // もう一度 Play: 終わった物も始めから。
    CHECK(TweenWorldOf(s).PlayMotions(s, &registry, lift) == 1 && TweenWorldOf(s).Playing(lift));
}

// --- 2D の物 ------------------------------------------------------------------------------------

RM_TEST(Tween_2DEntityUsesXYAndTurnsAroundZ) {
    RuntimeRegistry registry;
    Register(registry, tween::kPluginId, &tween::RegisterRuntime);
    Register(registry, tween_x_3d::kPluginId, &tween_x_3d::RegisterRuntime);  // (両方あってよい: 答えた方を使う)
    Register(registry, tween_x_2d::kPluginId, &tween_x_2d::RegisterRuntime);
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_2d::Sprite>()});
    const int bird = s.Create("bird");
    space2d::Transform2D& t = Add<space2d::Transform2D>(s, bird);
    t.position = {1, 1};
    game_x_2d::Sprite& sprite = Add<game_x_2d::Sprite>(s, bird);
    TweenWorld& world = TweenWorldOf(s);
    CHECK(world.Start(s, &registry, Ask(bird, TweenChannel::Position, {{5, 3, 99, 0}}, 1)));             // z は捨てる
    CHECK(world.Start(s, &registry, Ask(bird, TweenChannel::Rotation, {{10, 20, 90, 0}}, 1, EaseCurve::Linear, true)));  // z のまわり
    CHECK(world.Start(s, &registry, Ask(bird, TweenChannel::Scale, {{2, 3, 4, 0}}, 1)));
    CHECK(world.Start(s, &registry, Ask(bird, TweenChannel::Color, {{1, 0, 0, 0.5f}}, 1)));
    SystemRunner runner;
    Runner(runner, registry);
    runner.Advance(s, 0.5, 0);
    CHECK(Near(t.position.x, 3) && Near(t.position.y, 2) && Near(t.rotation, 45));
    runner.Advance(s, 0.5, 0);
    CHECK(Near(t.position.x, 5) && Near(t.position.y, 3) && Near(t.rotation, 90) && Near(t.scale.x, 2) && Near(t.scale.y, 3));
    CHECK(Near(sprite.color.r, 1) && Near(sprite.color.g, 0) && Near(sprite.color.a, 0.5f));
    CHECK(runner.Events().size() == 4);
}

// --- 剛体 (Tween × 物理) ------------------------------------------------------------------------

RM_TEST(Tween_RigidbodyIsKinematicWhileMovedAndCarriesWhatRidesOnIt) {
    RuntimeRegistry registry;
    Register(registry, physics::kPluginId, &physics::RegisterRuntime);
    Register(registry, tween::kPluginId, &tween::RegisterRuntime);
    Register(registry, tween_x_3d::kPluginId, &tween_x_3d::RegisterRuntime);
    Register(registry, tween_x_physics::kPluginId, &tween_x_physics::RegisterRuntime);
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<physics::Rigidbody>(), &reflect::TypeOf<physics::Collider>(),
                         &reflect::TypeOf<physics::Character>()});
    s.SetSettingTypes({&reflect::TypeOf<physics::PhysicsSettings>()});
    auto box = [&](const char* name, Vec3 at, Vec3 size) {
        const int id = s.Create(name);
        Add<space3d::Transform>(s, id).position = at;
        Add<physics::Collider>(s, id).size = size;
        return id;
    };
    box("floor", {0, -0.5f, 0}, {40, 1, 40});
    const int platform = box("platform", {0, 0.25f, 0}, {4, 0.5f, 4});
    Add<physics::Rigidbody>(s, platform).motion = physics::Motion::Dynamic;
    const int rider = box("rider", {0, 0.76f, 0}, {0.5f, 0.5f, 0.5f});
    physics::Rigidbody& riderBody = Add<physics::Rigidbody>(s, rider);
    riderBody.friction = 1;
    const int wall = box("wall", {0, 3, 10}, {1, 1, 1});  // コライダーだけ (動かない物)
    const int hero = s.Create("hero");
    Add<space3d::Transform>(s, hero);
    Add<physics::Character>(s, hero);

    SystemRunner runner;
    Runner(runner, registry);
    constexpr float kStep = 1.f / 60;
    for (int i = 0; i < 30; ++i) runner.Advance(s, kStep, kStep);  // 落ち着く
    const float riderStart = Get<space3d::Transform>(s, rider).position.x;

    TweenWorld& world = TweenWorldOf(s);
    // 6 秒でゆっくり 3 m (速くなる・遅くなるが摩擦より弱い: 上の箱は滑らずに運ばれる)。
    CHECK(world.Start(s, &registry, Ask(platform, TweenChannel::Position, {{3, 0, 0, 0}}, 6, EaseCurve::InOut, true)));
    CHECK(world.Start(s, &registry, Ask(wall, TweenChannel::Position, {{0, 0, 2, 0}}, 1, EaseCurve::Linear, true)));
    // キャラクターは動かさない (位置・回転だけ。大きさはよい)。
    std::string why;
    CHECK(!world.Start(s, &registry, Ask(hero, TweenChannel::Position, {{1, 0, 0, 0}}, 1), &why) && !why.empty());
    CHECK(!world.Start(s, &registry, Ask(hero, TweenChannel::Rotation, {{0, 90, 0, 0}}, 1)));
    CHECK(world.Start(s, &registry, Ask(hero, TweenChannel::Scale, {{1, 1, 1, 0}}, 0.1f)));

    runner.Advance(s, kStep, kStep);
    CHECK(Get<physics::Rigidbody>(s, platform).motion == physics::Motion::Kinematic);  // 動かす間だけ
    CHECK(s.Find(wall)->FindComponent(reflect::TypeOf<physics::Rigidbody>().name) != nullptr);  // コライダーだけの物: 剛体を足した
    for (int i = 0; i < 70; ++i) runner.Advance(s, kStep, kStep);  // 壁は 1 秒で終わる
    CHECK(s.Find(wall)->FindComponent(reflect::TypeOf<physics::Rigidbody>().name) == nullptr);  // 外した
    CHECK(Near(Get<space3d::Transform>(s, wall).position.z, 12));
    CHECK(Get<physics::Rigidbody>(s, platform).motion == physics::Motion::Kinematic);  // 床はまだ動いている
    for (int i = 0; i < 6 * 60; ++i) runner.Advance(s, kStep, kStep);
    CHECK(!world.Playing(platform));
    CHECK(Get<physics::Rigidbody>(s, platform).motion == physics::Motion::Dynamic);  // 元の動き方に戻った
    CHECK(Near(Get<space3d::Transform>(s, platform).position.x, 3, 0.05f));
    const space3d::Transform& r = Get<space3d::Transform>(s, rider);
    CHECK(r.position.x - riderStart > 2.7f && r.position.y > 0.5f);  // 上の箱は運ばれた (落ちていない)
}

// --- 書き出し: スクリプトだけで使う機能のプラグイン --------------------------------------------

RM_TEST(Tween_ExportFindsTheSdkHeadersScriptsInclude) {
    std::vector<std::string> found;
    game_production::QuotedIncludes("#include \"RM.h\"\r\n  #  include \"sub/RMTween.h\"\n// #include \"RMPhysics.h\"\n#include <vector>\n#include \"RM.h\"\n"
                                    "int x; // #include \"No.h\"\n#include\"Glued.h\"",
                                    found);
    CHECK((found == std::vector<std::string>{"RM.h", "RMTween.h", "Glued.h"}));
    // Tween は自分の SDK のヘッダーを口に出す (部品を使わずスクリプトだけで使っても、書き出したゲームに入る)。
    RuntimeRegistry registry;
    Register(registry, tween::kPluginId, &tween::RegisterRuntime);
    const auto headers = registry.Contributions<game_production::ScriptHeaderInfo>(game_production::kScriptHeaderPoint);
    CHECK(headers.size() == 1 && std::string(headers[0].item->header) == "RMTween.h" && headers[0].plugin == tween::kPluginId.Id());
}
