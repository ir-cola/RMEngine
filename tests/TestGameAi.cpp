// ゲームの AI (plugins/rm_engine/game_ai。docs/GAME_AI.md): 気づく計算 (視界の距離と角度・扇の縁・音の届く距離・覚えている時間・
// 黒板の名前・相手の選び方・見る番のずらし)、Play と同じ道 (登録したシステムを SystemRunner で物理と一緒に進める) で 3D と 2D の
// 目と耳 (見える・壁に隠れる・後ろは見えない・音で気づく・忘れる・イベント)、スクリプトの表 (RMAI.h)。
// A2: ルールの表 (.rmai: 上から調べる・問題・往復・見回りの点) と、焼いたナビの上で Play と同じ順に 見回り → 追う → 探す → 見回り。
// A3: 攻撃の合図の間・逃げる所・知らせる相手 (純粋)、声を出す・知らせる (群れ)、焼いたナビの上で 攻撃 (近づいて止まり、向いて合図・
// アニメーターへのトリガーの口)・逃げる・仲間が知らされて来る、スクリプトの Alert (版 3)。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_ai/runtime/AiPorts.h"
#include "rm_engine/game_ai/runtime/AiRules.h"
#include "rm_engine/game_ai/runtime/AiWorld.h"
#include "rm_engine/game_ai/runtime/Components.h"
#include "rm_engine/game_ai/runtime/Id.h"
#include "rm_engine/game_ai/runtime/Perception.h"
#include "rm_engine/game_ai/runtime/Register.h"
#include "rm_engine/game_ai/runtime/ScriptAi.h"
#include "rm_engine/game_ai/runtime/sdk/RMAIAbi.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_navigation/runtime/Components.h"
#include "rm_engine/game_x_navigation/runtime/Id.h"
#include "rm_engine/game_x_navigation/runtime/NavPorts.h"
#include "rm_engine/game_x_navigation/runtime/NavScene.h"
#include "rm_engine/game_x_navigation/runtime/Register.h"
#include "rm_engine/navigation/runtime/Bake.h"
#include "rm_engine/navigation/runtime/NavFile.h"
#include "rm_engine/navigation_x_3d/runtime/Id.h"
#include "rm_engine/navigation_x_3d/runtime/Register.h"
#include "rm_engine/path_x_3d/runtime/Id.h"
#include "rm_engine/path_x_3d/runtime/Register.h"
#include "rm_engine/paths/runtime/Id.h"
#include "rm_engine/paths/runtime/PathComponents.h"
#include "rm_engine/paths/runtime/Register.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/physics/runtime/Register.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <cmath>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_ai;
using game_production::Scene;
using game_production::SystemRunner;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }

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

// 物理と AI を登録した世界 (Play と同じく、登録したシステムを SystemRunner が並べて進める)。
struct AiPlay {
    RuntimeRegistry registry;
    SystemRunner runner;
    Scene scene;
    std::vector<game_production::SystemEvent> events;  // 進めた間に送ったイベント全部

    AiPlay() {
        Register(registry, physics::kPluginId, &physics::RegisterRuntime);
        Register(registry, game_ai::kPluginId, &game_ai::RegisterRuntime);
        const auto systems = game_production::RegisteredSystems(registry);
        runner.SetSystems(systems);
        runner.SetRegistry(&registry);
        scene.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<physics::Collider>(),
                                 &reflect::TypeOf<physics::Collider2D>(), &reflect::TypeOf<AiSenses>()});
        scene.SetSettingTypes({&reflect::TypeOf<physics::PhysicsSettings>()});
    }
    void Seconds(float s) {
        const int n = static_cast<int>(s * 60.f + 0.5f);
        for (int i = 0; i < n; ++i) {
            runner.Advance(scene, 1.0 / 60.0, 1.f / 60.f);
            events.insert(events.end(), runner.Events().begin(), runner.Events().end());
        }
    }
    int Count(const char* name, int target) const {
        int n = 0;
        for (const auto& e : events) n += e.name == name && e.target == target ? 1 : 0;
        return n;
    }
    const Board& BoardOf(int entity) {
        static const Board none;
        const AiWorld* w = FindAiWorld(scene);
        const AiWorld::Agent* a = w ? w->Find(entity) : nullptr;
        return a ? a->board : none;
    }
    int Put3D(const char* name, Vec3 at, const char* tag = "") {
        const int id = scene.Create(name);
        Add<space3d::Transform>(scene, id).position = at;
        scene.Find(id)->data.tag = tag;
        return id;
    }
    int Put2D(const char* name, Vec2 at, const char* tag = "") {
        const int id = scene.Create(name);
        Add<space2d::Transform2D>(scene, id).position = at;
        scene.Find(id)->data.tag = tag;
        return id;
    }
};

}  // namespace

RM_TEST(GameAiSightIsRangeAndAngle) {
    const Vec3 eye{0, 0, 0}, f{0, 0, 1};
    CHECK(InSight(eye, f, {0, 0, 10}, 15, 90));
    CHECK(!InSight(eye, f, {0, 0, 16}, 15, 90));     // 遠い
    CHECK(!InSight(eye, f, {0, 0, -5}, 15, 90));     // 後ろ
    CHECK(InSight(eye, f, {4.9f, 0, 5}, 15, 90));    // 45 度の内側
    CHECK(!InSight(eye, f, {5.2f, 0, 5}, 15, 90));   // 45 度の外側
    CHECK(InSight(eye, f, {0, 0, -5}, 15, 360));     // まわり全部
    CHECK(InSight(eye, {0, 0, 0}, {0, 0, -5}, 15, 30));  // 前が無い: 距離だけ
    CHECK(InSight(eye, f, eye, 15, 10));             // 目の所
    // 扇の縁: 左の縁 → 右の縁、半径のところ。上を向いた前でも水平に。
    const std::vector<Vec3> arc = SightArc(eye, {0, 0.5f, 1}, {0, 1, 0}, 10, 90, 4);
    CHECK(arc.size() == 5);
    for (const Vec3& p : arc) CHECK(Near(std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z), 10, 1e-3f) && Near(p.y, 0));
    CHECK(Near(arc[2].z, 10, 1e-3f) && Near(arc[2].x, 0));
    CHECK(Near(arc.front().x, -arc.back().x) && std::fabs(arc.front().x) > 7.f);
    // 2D: 奥 (0, 0, 1) のまわりに回る扇は平面の中。
    for (const Vec3& p : SightArc(eye, {1, 0, 0}, {0, 0, 1}, 5, 120, 6)) CHECK(Near(p.z, 0));
}

RM_TEST(GameAiHearingAndMemory) {
    CHECK(Hears({0, 0, 0}, {0, 0, 9}, 10, 1));
    CHECK(!Hears({0, 0, 0}, {0, 0, 11}, 10, 1));
    CHECK(Hears({0, 0, 0}, {0, 0, 19}, 10, 2));   // 大きい音は遠くまで
    CHECK(!Hears({0, 0, 0}, {0, 0, 1}, 0, 5));    // 聞かない耳
    CHECK(!Hears({0, 0, 0}, {0, 0, 1}, 10, 0));   // 大きさ 0

    Board b;
    const SenseParams p{2.f};
    SenseInput look;
    look.checked = true, look.seen = 7, look.seenAt = {0, 0, 5}, look.targetNow = Vec3{0, 0, 5};
    BoardChange c = StepBoard(b, look, p, 0.1f);
    CHECK(c.noticed && c.sawNow && !c.lost && b.seen && b.aware && b.target == 7 && Near(b.sinceSeen, 0));
    // 見る番でない刻み: 見えたまま、相手の今の位置を追う。
    SenseInput still;
    still.targetNow = Vec3{1, 0, 6};
    c = StepBoard(b, still, p, 0.1f);
    CHECK(!c.noticed && b.seen && Near(b.known.x, 1) && Near(b.known.z, 6));
    // 見失う: 覚えている間は気づいたまま、最後に見た所を持つ。
    SenseInput gone;
    gone.checked = true, gone.targetNow = Vec3{9, 0, 9};
    StepBoard(b, gone, p, 0.1f);
    CHECK(!b.seen && b.aware && b.target == 7 && Near(b.known.x, 1));
    CHECK(Near(static_cast<float>(*BoardValue(b, {0, 0, 0}, "lostFor")), 0.1f, 1e-4f));
    for (int i = 0; i < 18; ++i) StepBoard(b, gone, p, 0.1f);
    CHECK(b.aware);
    c = StepBoard(b, gone, p, 0.2f);  // 2 秒を過ぎた
    CHECK(c.lost && !b.aware && b.target == 0);
    // 音: 気づくタグの物の音はその物を相手に、ほかの音は所だけ。
    Board h;
    SenseInput noise;
    noise.heard = true, noise.heardAt = {3, 0, 0}, noise.heardMaker = 9;
    c = StepBoard(h, noise, p, 0.1f);
    CHECK(c.noticed && !c.sawNow && h.heard && h.target == 9 && Near(h.known.x, 3));
    Board rock;
    SenseInput thud;
    thud.heard = true, thud.heardAt = {-2, 0, 0};
    StepBoard(rock, thud, p, 0.1f);
    CHECK(rock.aware && rock.target == 0 && Near(rock.known.x, -2));
    // 知らされた (A3 の口): 気づくのは次の刻み (そこで「気づいた」)。
    Board al;
    Alert(al, 5, {4, 0, 4});
    CHECK(al.alerted && al.target == 5 && Near(al.known.z, 4));
    c = StepBoard(al, SenseInput{}, p, 0.1f);
    CHECK(c.noticed && al.aware && al.alerted && al.target == 5);
}

RM_TEST(GameAiBoardNamesAndTargets) {
    Board b;
    b.seen = true, b.aware = true, b.target = 3, b.known = {0, 0, 4}, b.stateTime = 2.5f;
    b.values.emplace_back("hp", 0.25f);
    const Vec3 self{0, 0, 1};
    CHECK(*BoardValue(b, self, "見えている") == 1.0 && *BoardValue(b, self, "seen") == 1.0);
    CHECK(Near(static_cast<float>(*BoardValue(b, self, "距離")), 3) && Near(static_cast<float>(*BoardValue(b, self, "distance")), 3));
    CHECK(Near(static_cast<float>(*BoardValue(b, self, "時間")), 2.5f));
    CHECK(*BoardValue(b, self, "相手がいる") == 1.0 && *BoardValue(b, self, "hasTarget") == 1.0);
    CHECK(Near(static_cast<float>(*BoardValue(b, self, "hp")), 0.25f));
    CHECK(!BoardValue(b, self, "mp").has_value());
    Board none;
    CHECK(*BoardValue(none, self, "距離") >= kNever && *BoardValue(none, self, "気づいている") == 0.0);
    CHECK(IsBuiltinName("聞こえた") && IsBuiltinName("arrived") && !IsBuiltinName("hp"));
    // 相手: 今の相手が見えていればそのまま、いなければ一番近い物。
    const std::vector<Candidate> v{{1, {}, 5}, {2, {}, 2}, {3, {}, 9}};
    CHECK(ChooseTarget(v, 3) == 3);
    CHECK(ChooseTarget(v, 0) == 2);
    CHECK(ChooseTarget(v, 8) == 2);
    CHECK(ChooseTarget({}, 3) == 0);
    // 見る番: 間隔ごと、AI ごとにずれる。
    float clock = FirstCheck(1, 0.1f);
    CHECK(clock >= 0 && clock < 0.1f && !Near(FirstCheck(1, 0.1f), FirstCheck(2, 0.1f)));
    int due = 0;
    for (int i = 0; i < 60; ++i) due += CheckDue(clock, 0.1f, 1.f / 60.f) ? 1 : 0;
    CHECK(due >= 9 && due <= 11);  // 1 秒に約 10 回
    float every = 0;
    CHECK(CheckDue(every, 0, 1.f / 60.f));
}

// 3D: 前の相手は見え、壁に隠れると見えず、後ろは見えない。音で気づき、覚えている時間で忘れる。
RM_TEST(GameAiSensesIn3DLikePlay) {
    AiPlay play;
    const int guard = play.Put3D("見張り", {0, 0, 0});
    AiSenses& s = Add<AiSenses>(play.scene, guard);
    s.memory = 1.f;
    const int player = play.Put3D("プレイヤー", {0, 0, 8}, "Player");
    const int other = play.Put3D("箱 (タグ違い)", {0, 0, 6}, "Crate");
    (void)other;
    play.Seconds(0.5f);
    const Board& b = play.BoardOf(guard);
    CHECK(b.seen && b.target == player && b.aware);
    CHECK(play.Count(kNoticedEvent, guard) == 1);
    CHECK(Near(static_cast<float>(*BoardValue(b, {0, 0, 0}, "距離")), 8, 0.05f));

    // 間に壁 (動かないコライダー): 見えない (覚えている間は気づいている)。
    const int wall = play.Put3D("壁", {0, 1, 4});
    Add<physics::Collider>(play.scene, wall).size = {6, 4, 0.5f};
    play.Seconds(0.3f);
    CHECK(!play.BoardOf(guard).seen && play.BoardOf(guard).aware);
    play.Seconds(1.2f);  // 覚えている時間 (1 秒) を過ぎた
    CHECK(!play.BoardOf(guard).aware && play.BoardOf(guard).target == 0);
    CHECK(play.Count(kLostEvent, guard) == 1);
    // 「物に隠れると見えない」を切ると、壁の向こうも見える。
    Get<AiSenses>(play.scene, guard).occlusion = false;
    play.Seconds(0.3f);
    CHECK(play.BoardOf(guard).seen);
    Get<AiSenses>(play.scene, guard).occlusion = true;
    {
        const int gone[] = {wall};
        play.scene.Delete(gone);
    }

    // 後ろ (視界の外) は見えない。音 (気づくタグの物が鳴らした) で気づく。
    Get<space3d::Transform>(play.scene, player).position = {0, 0, -6};
    play.Seconds(1.5f);
    CHECK(!play.BoardOf(guard).seen && !play.BoardOf(guard).aware);
    AiWorldOf(play.scene).MakeNoise({0, 0, -6}, 1.f, player);
    play.Seconds(0.05f);
    CHECK(play.BoardOf(guard).heard && play.BoardOf(guard).target == player && !play.BoardOf(guard).seen);
    // 遠すぎる音は聞こえない。
    play.Seconds(1.5f);
    AiWorldOf(play.scene).MakeNoise({0, 0, -30}, 1.f, player);
    play.Seconds(0.05f);
    CHECK(!play.BoardOf(guard).aware);
    // 振り向く (Transform を回す): 見える。
    Get<space3d::Transform>(play.scene, guard).rotation = {0, 180, 0};
    play.Seconds(0.3f);
    CHECK(play.BoardOf(guard).seen);
    // 部品を外すと黒板を捨てる。
    play.scene.RemoveComponent(guard, reflect::TypeOf<AiSenses>().name);
    play.Seconds(0.05f);
    CHECK(FindAiWorld(play.scene)->Find(guard) == nullptr);
}

// 2D (上から見る): 動いた向きが前。壁 (コライダー 2D) に隠れる。横から見る: 目の高さを上へ。
RM_TEST(GameAiSensesIn2DLikePlay) {
    AiPlay play;
    const int guard = play.Put2D("見張り", {0, 0});
    AiSenses& s = Add<AiSenses>(play.scene, guard);
    s.sightRange = 10, s.loseRange = 12, s.facing2D = Facing2D::Rotation;
    const int player = play.Put2D("プレイヤー", {6, 0}, "Player");
    play.Seconds(0.3f);
    CHECK(play.BoardOf(guard).seen && play.BoardOf(guard).target == player);
    // 2D の物は 3D の物を見ない。
    const int ghost = play.Put3D("3D のプレイヤー", {-3, 0, 0}, "Player");
    (void)ghost;
    Get<space3d::Transform>(play.scene, ghost).position = {6, 0, 0};
    // 壁。
    const int wall = play.Put2D("壁", {3, 0});
    Add<physics::Collider2D>(play.scene, wall).size = {0.5f, 4};
    play.Seconds(0.3f);
    CHECK(!play.BoardOf(guard).seen);
    {
        const int gone[] = {wall};
        play.scene.Delete(gone);
    }
    play.Seconds(0.3f);
    CHECK(play.BoardOf(guard).seen);
    // 左を向かせる (回転 180): 右の相手は見えない。
    Get<space2d::Transform2D>(play.scene, guard).rotation = 180;
    play.Seconds(0.3f);
    CHECK(!play.BoardOf(guard).seen);
    // 動いた向き: 右へ動けば右が前。
    Get<AiSenses>(play.scene, guard).facing2D = Facing2D::Moved;
    Get<space2d::Transform2D>(play.scene, guard).position = {0.5f, 0};
    play.Seconds(0.3f);
    CHECK(play.BoardOf(guard).seen);
    const AiWorld::Agent* a = FindAiWorld(play.scene)->Find(guard);
    CHECK(a && a->eye.flat && Near(a->eye.forward.x, 1) && Near(a->eye.eye.y, 0));
    // 横から見る: 前は左右だけ、目の高さは上へ。
    Get<AiSenses>(play.scene, guard).facing2D = Facing2D::Sideways;
    play.Seconds(0.05f);
    a = FindAiWorld(play.scene)->Find(guard);
    CHECK(a && a->eye.side && Near(a->eye.eye.y, 1.6f) && Near(a->eye.forward.y, 0));
}

RM_TEST(GameAiScriptPartAnswers) {
    AiPlay play;
    const int guard = play.Put3D("見張り", {0, 0, 0});
    Add<AiSenses>(play.scene, guard);
    const int player = play.Put3D("プレイヤー", {0, 0, 5}, "Player");
    game_production::ScriptWorld world;
    world.scene = &play.scene;
    const auto& part = ScriptAiPart();
    CHECK(std::string(part.name) == RM_PART_AI && part.version == RM_PART_AI_VERSION3);  // (版 3 の表は版 2・版 1 の表を先頭に持つ)
    const auto* api = static_cast<const RmAiApi*>(part.table);
    // 最初の刻みの前: 何も無い。
    CHECK(api->canSee(&world, guard) == 0 && api->target(&world, guard) == 0);
    play.Seconds(0.3f);
    CHECK(api->canSee(&world, guard) == 1 && api->isAware(&world, guard) == 1);
    CHECK(api->target(&world, guard) == static_cast<uint64_t>(player));
    float at[3] = {};
    CHECK(api->lastKnown(&world, guard, at) == 1 && Near(at[2], 5));
    float v = -1;
    CHECK(api->value(&world, guard, "距離", &v) == 1 && Near(v, 5, 0.05f));
    CHECK(api->setValue(&world, guard, "hp", 0.5f) == 1 && api->value(&world, guard, "hp", &v) == 1 && Near(v, 0.5f));
    CHECK(api->setValue(&world, guard, "見えている", 0) == 0);  // 決まった名前は書けない
    CHECK(api->value(&world, guard, "mp", &v) == 0);
    CHECK(api->canSee(&world, player) == 0);  // AI でない物
    // 音: maker が気づくタグの物。
    Get<space3d::Transform>(play.scene, player).position = {0, 0, -5};
    play.Seconds(6.f);
    CHECK(api->isAware(&world, guard) == 0);
    const float noise[3] = {0, 0, -5};
    api->makeNoise(&world, noise, 1.f, player);
    play.Seconds(0.05f);
    CHECK(api->isAware(&world, guard) == 1 && api->canSee(&world, guard) == 0 && api->target(&world, guard) == static_cast<uint64_t>(player));
}

// --- A2: ルールの表と動き ------------------------------------------------------------------

RM_TEST(GameAiRulesPickTheFirstTrueRow) {
    // 見本: 見回り → 見えたら追う → 見失ったら探す → 着いたか忘れたら見回り。
    const CompiledAiRules r = CompileAiRules(SampleAiRules());
    CHECK(r.states.size() == 3 && r.initial == 0 && r.rules.size() == 3);
    for (const CompiledAiRule& cr : r.rules) CHECK(cr.problem.empty() && !cr.broken);
    Board b;
    EnterState(b, r.initial);
    std::vector<AiRuleCheck> checks;
    int rule = -2;
    CHECK(StepAiRules(r, b, {0, 0, 0}, &rule, &checks) == -1 && rule == -1);
    CHECK(checks.size() == 3 && checks[0] == AiRuleCheck::False && checks[1] == AiRuleCheck::NotHere && checks[2] == AiRuleCheck::NotHere);
    b.seen = b.aware = true;
    CHECK(StepAiRules(r, b, {0, 0, 0}, &rule, &checks) == 1 && rule == 0 && checks[0] == AiRuleCheck::Chosen && checks[1] == AiRuleCheck::Below);
    EnterState(b, 1);
    CHECK(StepAiRules(r, b, {0, 0, 0}, &rule) == -1 && rule == 0);  // (先が今の状態: 移らない)
    b.seen = false;
    CHECK(StepAiRules(r, b, {0, 0, 0}, &rule) == 2 && rule == 1);
    EnterState(b, 2);
    CHECK(Near(b.stateTime, 0) && !b.arrived);
    CHECK(StepAiRules(r, b, {0, 0, 0}) == -1);
    b.arrived = true;
    CHECK(StepAiRules(r, b, {0, 0, 0}) == 0);

    // 問題: 式の間違い・無い状態は当たらない。知らない名前は 0 として調べる (当たることはある)。値は黒板に入る。
    AiRules bad = SampleAiRules();
    bad.values = {{"hp", AiValueType::Number, 1.f}, {"angry", AiValueType::Bool, 3.f}};
    bad.rules = {{"", "見えている &&", "追う"}, {"どこか", "", "追う"}, {"", "", "無い"}, {"", "mood < 1", "探す"}, {"", "hp < 0.5 || angry", "追う"}};
    bad.initial = "探す";
    const CompiledAiRules rb = CompileAiRules(bad);
    CHECK(rb.initial == 2);
    CHECK(rb.rules[0].broken && rb.rules[1].broken && rb.rules[2].broken && !rb.rules[3].broken && !rb.rules[4].broken);
    CHECK(rb.rules[3].problem.find("mood") != std::string::npos && rb.rules[4].problem.empty());
    Board b2;
    SeedValues(b2, rb);
    CHECK(FindValue(b2, "hp") && Near(*FindValue(b2, "hp"), 1) && Near(*FindValue(b2, "angry"), 1));
    *FindValue(b2, "hp") = 0.2f;
    SeedValues(b2, rb);  // (スクリプトが入れた値は残す)
    CHECK(Near(*FindValue(b2, "hp"), 0.2f));
    EnterState(b2, 0);
    CHECK(StepAiRules(rb, b2, {0, 0, 0}, &rule, &checks) == 2 && rule == 3 && checks[0] == AiRuleCheck::Broken);  // mood = 0 < 1
    CHECK(CompileAiRules(AiRules{}).initial == -1);

    // ファイルの往復 (知らないキーは書き戻す)。
    std::string text = WriteAiRules(bad);
    text.insert(text.find('{') + 1, "\"future\": 5,");
    reflect::Unknowns unknowns;
    const auto back = ReadAiRules(text, nullptr, &unknowns);
    CHECK(back && back->rules.size() == 5 && back->values.size() == 2 && back->initial == "探す" && back->states[1].action == AiAction::Chase);
    CHECK(back && WriteAiRules(*back, &unknowns).find("future") != std::string::npos);
    std::string err;
    CHECK(!ReadAiRules("{\"kind\": \"rm_engine.animator_rules\"}", &err) && !err.empty());

    // 見回りの点: 線は端で引き返す・輪は回る。
    int dir = 1, p = 0;
    std::vector<int> seq;
    for (int i = 0; i < 6; ++i) seq.push_back(p = NextPatrolPoint(3, p, dir, false));
    CHECK((seq == std::vector<int>{1, 2, 1, 0, 1, 2}));
    dir = 1, p = 0, seq.clear();
    for (int i = 0; i < 4; ++i) seq.push_back(p = NextPatrolPoint(3, p, dir, true));
    CHECK((seq == std::vector<int>{1, 2, 0, 1}));
    CHECK(NextPatrolPoint(1, 0, dir, false) == 0);
    CHECK(WanderSeed(5, 1) == WanderSeed(5, 1) && WanderSeed(5, 1) != WanderSeed(5, 2) && WanderSeed(5, 1) != WanderSeed(6, 1));
}

namespace {

constexpr char kRulesGuid[] = "000000000000000000000000000a1001";
constexpr char kNavGuid[] = "000000000000000000000000000a1002";
constexpr char kRules2Guid[] = "000000000000000000000000000a1003";

// 床 (20 x 20) を焼いたナビメッシュ・道・AI のルール (.rmai) のある 3D の世界 (Play と同じく、登録したシステムを
// SystemRunner が並べて進める: AI (-20) → ナビ (-10) → 物理 → 道)。
struct AiNavPlay : AiPlay {
    std::string baked, rules, rules2;  // (rules / rules2 は最初の刻みの前なら変えてよい: 読むのは AI の最初の刻み)
    AiNavPlay() {
        Register(registry, navigation_x_3d::kPluginId, &navigation_x_3d::RegisterRuntime);
        Register(registry, game_x_navigation::kPluginId, &game_x_navigation::RegisterRuntime);
        Register(registry, path::kPluginId, &path::RegisterRuntime);
        Register(registry, path_x_3d::kPluginId, &path_x_3d::RegisterRuntime);
        const auto systems = game_production::RegisteredSystems(registry);
        runner.SetSystems(systems);
        scene.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<physics::Collider>(),
                                 &reflect::TypeOf<physics::Collider2D>(), &reflect::TypeOf<AiSenses>(), &reflect::TypeOf<AiBrain>(),
                                 &reflect::TypeOf<game_x_3d::MeshRenderer>(), &reflect::TypeOf<game_x_navigation::NavMeshVolume>(),
                                 &reflect::TypeOf<game_x_navigation::NavAgent>(), &reflect::TypeOf<path::Path>()});
        scene.SetSettingTypes({&reflect::TypeOf<physics::PhysicsSettings>(), &reflect::TypeOf<game_x_navigation::NavSettings>()});
        // 床と、それを焼いた .rmnav。
        const int floor = Put3D("床", {0, 0, 0});
        Get<space3d::Transform>(scene, floor).scale = {2, 1, 2};
        Add<game_x_3d::MeshRenderer>(scene, floor).shape = game_x_3d::MeshShape::Plane;
        const int vol = Put3D("ナビ", {0, 1, 0});
        Add<game_x_navigation::NavMeshVolume>(scene, vol).size = {22, 6, 22};
        const game_x_navigation::Worlds worlds = game_x_navigation::WorldsOf(scene);
        const auto v = game_x_navigation::FindVolume(scene, worlds, vol);
        CHECK(v.has_value());
        std::vector<const game_x_navigation::NavSourceInfo*> sources;
        for (const auto& c : registry.Contributions<game_x_navigation::NavSourceInfo>(game_x_navigation::kNavSourcePoint)) sources.push_back(c.item);
        navigation::NavInput in;
        CHECK(v && game_x_navigation::CollectInput(scene, worlds, *v, sources, nullptr, {}, in));
        navigation::NavData d;
        CHECK(v && navigation::Bake(in, game_x_navigation::BakeOptionsOf(*v, scene.Setting<game_x_navigation::NavSettings>()->agentTypes.front()), {}, nullptr,
                                    d, nullptr));
        navigation::NavFileHead h;
        h.agentType = 1;
        baked = navigation::WriteNavFile(d, h);
        Get<game_x_navigation::NavMeshVolume>(scene, vol).baked = AssetRef{kNavGuid};
        rules = WriteAiRules(SampleAiRules());
        game_production::AssetAccess assets;
        assets.bytes = [this](const AssetRef& r) -> std::optional<std::string> {
            if (r.guid == kNavGuid) return baked;
            if (r.guid == kRulesGuid) return rules;
            if (r.guid == kRules2Guid) return rules2;
            return std::nullopt;
        };
        runner.SetAssets(std::move(assets));
    }
    // 見張り: 目と耳・AI (見本のルール)・ナビの動く者。
    int Guard(const char* name, Vec3 at, int patrol) {
        const int id = Put3D(name, at);
        Add<AiSenses>(scene, id).sightRange = 8;
        Get<AiSenses>(scene, id).loseRange = 10;
        Get<AiSenses>(scene, id).memory = 2;
        AiBrain& brain = Add<AiBrain>(scene, id);
        brain.rules = AssetRef{kRulesGuid};
        brain.patrol = EntityRef{static_cast<uint64_t>(patrol)};
        brain.wanderRadius = 4;
        brain.wanderWait = 0.2f;
        Add<game_x_navigation::NavAgent>(scene, id).speed = 4;
        return id;
    }
    Vec3 At(int id) { return Get<space3d::Transform>(scene, id).position; }
    std::string StateOf(int id) {
        const AiWorld* w = FindAiWorld(scene);
        const AiWorld::Agent* a = w ? w->Find(id) : nullptr;
        return a && a->rules && a->board.state >= 0 ? a->rules->states[static_cast<size_t>(a->board.state)].name : std::string();
    }
    // AIState の text の並び (`id` の)。
    std::vector<std::string> States(int id) const {
        std::vector<std::string> out;
        for (const auto& e : events) {
            if (e.name == std::string(kStateEvent) && e.target == id) out.push_back(e.text);
        }
        return out;
    }
};

float Dist(Vec3 a, Vec3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }

}  // namespace

RM_TEST(GameAiPatrolChaseSearchLikePlay) {
    AiNavPlay play;
    // 見回る道: 線の道 2 点 (z = -6 と z = 6。端で 0.3 秒待つ)。
    const int road = play.Put3D("道", {-6, 0, 0});
    path::Path& p = Add<path::Path>(play.scene, road);
    p.points = {path::PathPoint{{0, 0, -6}}, path::PathPoint{{0, 0, 6}}};
    p.points[0].wait = p.points[1].wait = 0.3f;
    const int guard = play.Guard("見張り", {-6, 0, 0}, road);
    const int wanderer = play.Guard("うろうろ", {6, 0, 6}, 0);
    const int player = play.Put3D("プレイヤー", {8, 0, -8}, "Player");
    // 見回り: 道の端から端へ (行ったり来たり)。
    float minZ = 0, maxZ = 0, wanderFar = 0;
    for (int i = 0; i < 60 * 9; ++i) {
        play.Seconds(1.f / 60);
        minZ = std::min(minZ, play.At(guard).z);
        maxZ = std::max(maxZ, play.At(guard).z);
        wanderFar = std::max(wanderFar, Dist(play.At(wanderer), {6, 0, 6}));
    }
    CHECK(play.StateOf(guard) == "見回り" && play.States(guard) == std::vector<std::string>{"見回り"});
    CHECK(minZ < -5 && maxZ > 5);
    CHECK(std::fabs(play.At(guard).x + 6) < 1.f);
    // うろうろ: 道が無い物は、始めにいた所のまわり (半径 4) を歩く。
    CHECK(wanderFar > 0.5f && wanderFar < 4.6f);
    CHECK(play.StateOf(wanderer) == "見回り" && !play.BoardOf(wanderer).aware);
    // 見張りの前 3 m にプレイヤー → 追う (近づく)。
    const Board& b = play.BoardOf(guard);
    CHECK(!b.aware);
    const space3d::Mat4 m = space3d::LocalMatrix(Get<space3d::Transform>(play.scene, guard));
    const Vec3 g = play.At(guard), f = space3d::TransformPoint(m, {0, 0, 1});
    const Vec3 ahead{g.x + (f.x - g.x) * 3, 0, g.z + (f.z - g.z) * 3};
    Get<space3d::Transform>(play.scene, player).position = ahead;
    play.Seconds(0.3f);
    CHECK(play.StateOf(guard) == "追う" && play.BoardOf(guard).seen);
    play.Seconds(0.5f);
    CHECK(Dist(play.At(guard), ahead) < 2.5f);
    // 消える (遠くへ) → 探す: 最後に見た所へ行き、まわりを見回して、見回りに戻る。
    Get<space3d::Transform>(play.scene, player).position = {9, 0, 9};
    play.Seconds(0.3f);
    CHECK(play.StateOf(guard) == "探す");
    play.Seconds(12.f);
    const std::vector<std::string> seq = play.States(guard);
    CHECK(seq.size() >= 4 && seq[1] == "追う" && seq[2] == "探す" && seq[3] == "見回り");
    CHECK(play.StateOf(guard) == "見回り");

    // スクリプト: 今の状態の名前・ルールを待たずに移る (AIState も送る)。
    game_production::ScriptWorld sw;
    sw.scene = &play.scene;
    const auto* api = static_cast<const RmAiApi2*>(ScriptAiPart().table);
    char name[64] = {};
    CHECK(ScriptAiPart().version >= RM_PART_AI_VERSION2);
    CHECK(api->state(&sw, static_cast<uint64_t>(guard), name, sizeof(name)) > 0 && std::string(name) == "見回り");
    CHECK(api->setState(&sw, static_cast<uint64_t>(guard), "追う") == 1);
    CHECK(api->setState(&sw, static_cast<uint64_t>(guard), "無い") == 0);
    play.Seconds(1.f / 60);
    CHECK(play.States(guard).back() == "追う");
    CHECK(api->state(&sw, static_cast<uint64_t>(player), name, sizeof(name)) == 0);
}

// --- A3: 攻撃・逃げる・群れ ----------------------------------------------------------------

RM_TEST(GameAiAttackFleeAndAlertMath) {
    // 攻撃の合図: 届いたらすぐ 1 回目、その後は間の秒ごと。届いていない間も時間は進む。
    float clock = 0;
    CHECK(AttackDue(clock, 0.5f, 0.1f, true) && Near(clock, 0.5f));
    int n = 0;
    for (int i = 0; i < 20; ++i) n += AttackDue(clock, 0.5f, 0.1f, true) ? 1 : 0;  // 2 秒
    CHECK(n == 4);
    clock = 0.5f;
    CHECK(!AttackDue(clock, 0.5f, 0.3f, false) && Near(clock, 0.2f));
    CHECK(!AttackDue(clock, 0.5f, 0.1f, true) && AttackDue(clock, 0.5f, 0.1f, true));
    float every = 0;
    CHECK(AttackDue(every, 0, 0.016f, true) && AttackDue(every, 0, 0.016f, true));  // 間 0: 毎刻み
    // 逃げる所: 相手から自分の向きへ、相手から `distance` の所。3D は高さを見ない・2D は平面。
    const Vec3 p = FleePoint({0, 1, 2}, {0, 0, 0}, 10, false, {});
    CHECK(Near(p.x, 0) && Near(p.y, 1) && Near(p.z, 10));
    const Vec3 q = FleePoint({3, 4, 0}, {0, 0, 0}, 10, true, {});
    CHECK(Near(q.x, 6) && Near(q.y, 8) && Near(q.z, 0));
    const Vec3 same = FleePoint({1, 0, 1}, {1, 0, 1}, 5, false, {0, 0, -2});
    CHECK(Near(same.x, 1) && Near(same.z, -4));
    const Vec3 none = FleePoint({1, 0, 1}, {1, 0, 1}, 5, false, {});
    CHECK(Near(none.x, 6) && Near(none.z, 1));
    // 知らせる相手: 自分でない・同じチーム・同じ空間・距離の中。
    const Mate mates[] = {{1, "敵", {0, 0, 0}, false}, {2, "敵", {5, 0, 0}, false}, {3, "敵", {20, 0, 0}, false},
                          {4, "村", {1, 0, 0}, false}, {5, "敵", {2, 0, 0}, true},  {6, "", {1, 0, 0}, false}};
    CHECK(AlertReceivers(mates, 1, "敵", {0, 0, 0}, 12, false) == std::vector<int>{2});
    CHECK(AlertReceivers(mates, 1, "敵", {0, 0, 0}, 30, false) == (std::vector<int>{2, 3}));
    CHECK(AlertReceivers(mates, 1, "", {0, 0, 0}, 30, false).empty());  // (チームが空: 仲間がいない)
    CHECK(AlertReceivers(mates, 0, "敵", {0, 0, 0}, 3, true) == std::vector<int>{5});
    CHECK(AlertReceivers(mates, 1, "敵", {0, 0, 0}, 0, false).empty());
}

// 群れ: 知らせる (同じチームの近くの AI の黒板へ直に) と 声を出す (聞こえた AI が来る)。知らされた AI は知らせ直さない。
RM_TEST(GameAiAlertAndShoutLikePlay) {
    AiPlay play;
    const int guard = play.Put3D("見張り", {0, 0, 0});
    Add<AiSenses>(play.scene, guard).call = AiCall::Both;
    // 仲間 (同じチーム・後ろ向き: 自分では見えない)・よそ者 (チーム違い・後ろ向き)・遠い仲間 (知らせる距離の外)。
    auto behind = [&](const char* name, Vec3 at, const char* team) {
        const int id = play.Put3D(name, at);
        Get<space3d::Transform>(play.scene, id).rotation = {0, 180, 0};  // (-Z を向く)
        AiSenses& s = Add<AiSenses>(play.scene, id);
        s.team = team;
        s.hearingRange = 0;  // (声は聞かない: 知らせだけを見る)
        return id;
    };
    const int mate = behind("仲間", {3, 0, 0}, "敵");
    const int stranger = behind("よそ者", {-3, 0, 0}, "よそ");
    const int distant = behind("遠い仲間", {0, 0, -20}, "敵");
    // 聞く者 (チーム違い・後ろ向き・聞こえる距離 10): 声を聞いて気づく。
    const int listener = play.Put3D("聞く者", {0, 0, -5});
    Get<space3d::Transform>(play.scene, listener).rotation = {0, 180, 0};
    Add<AiSenses>(play.scene, listener).team = "村";
    const int player = play.Put3D("プレイヤー", {0, 0, 6}, "Player");
    play.Seconds(0.4f);
    CHECK(play.BoardOf(guard).seen && play.BoardOf(guard).target == player);
    CHECK(play.BoardOf(mate).alerted && play.BoardOf(mate).aware && play.BoardOf(mate).target == player && !play.BoardOf(mate).seen);
    CHECK(Near(play.BoardOf(mate).known.z, 6, 0.1f));
    CHECK(!play.BoardOf(stranger).aware && !play.BoardOf(distant).aware);
    bool told = false;
    for (const auto& e : play.events) told = told || (e.name == std::string(kNoticedEvent) && e.target == mate && e.text == "alert" && e.entity == player);
    CHECK(told && play.Count(kNoticedEvent, mate) == 1);
    // 声: 聞く者は音 (見張りの所) を聞き、相手は分からない (鳴らしたのは気づくタグの物ではない)。
    CHECK(play.BoardOf(listener).heard && play.BoardOf(listener).aware && play.BoardOf(listener).target == 0);
    CHECK(Near(play.BoardOf(listener).known.z, 0, 0.1f));
    // 知らされた仲間は知らせ直さない (遠い仲間は仲間から 20 の所: 仲間の知らせる距離 12 の外なので、どのみち届かない)。
    play.Seconds(0.5f);
    CHECK(!play.BoardOf(distant).aware);
    // スクリプトの Alert (版 3): 知らせる距離を広げた見張りから、遠い仲間へ。目と耳の無い物からは 0。
    Get<AiSenses>(play.scene, guard).alertRange = 30;
    game_production::ScriptWorld sw;
    sw.scene = &play.scene;
    const auto* api = static_cast<const RmAiApi3*>(ScriptAiPart().table);
    const float at[3] = {0, 0, 6};
    play.Seconds(1.f / 60);  // (知らせる距離は刻みごとに読む)
    CHECK(api->alert(&sw, static_cast<uint64_t>(guard), static_cast<uint64_t>(player), at) == 1);
    CHECK(api->alert(&sw, static_cast<uint64_t>(player), 0, at) == 0);
    play.Seconds(2.f / 60);
    CHECK(play.BoardOf(distant).alerted && play.BoardOf(distant).aware && play.BoardOf(distant).target == player);
    CHECK(!play.BoardOf(stranger).alerted);
}

namespace {

// 攻撃の合図の口 (つなぎ ゲームの AI × アニメーションの代わり): 受けた合図を覚える。
std::vector<std::pair<int, std::string>> gSignals;
void RecordSignal(Scene&, int entity, std::string_view trigger) { gSignals.emplace_back(entity, std::string(trigger)); }
void RegisterRecorder(RuntimeRegistry& r) {
    static const AttackSignalInfo kSignal{&RecordSignal};
    r.Contribute(kAttackSignalPoint, kSignal);
}
constexpr PluginIdLiteral kRecorderId{"test", "ai_signal"};

AiRules AttackRules() {
    AiRules r;
    AiState wait;
    wait.name = "待つ";
    AiState attack;
    attack.name = "攻撃";
    attack.action = AiAction::Attack;
    attack.attackRange = 2;
    attack.attackInterval = 0.5f;
    attack.attackTrigger = "swing";
    r.states = {wait, attack};
    r.rules = {AiRule{"待つ", "気づいている", "攻撃"}, AiRule{"攻撃", "!気づいている", "待つ"}};
    return r;
}
AiRules FleeRules() {
    AiRules r;
    AiState wait;
    wait.name = "待つ";
    AiState flee;
    flee.name = "逃げる";
    flee.action = AiAction::Flee;
    flee.fleeDistance = 9;
    r.states = {wait, flee};
    r.rules = {AiRule{"待つ", "気づいている", "逃げる"}, AiRule{"逃げる", "!気づいている", "待つ"}};
    return r;
}

float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

}  // namespace

// 焼いたナビの上で: 見張りが近づいて止まり、相手を向いて間の秒ごとに合図 (イベントと口)。知らされた仲間も来る。村人は逃げる。
RM_TEST(GameAiAttackFleeLikePlay) {
    AiNavPlay play;
    gSignals.clear();
    Register(play.registry, kRecorderId, &RegisterRecorder);
    play.rules = WriteAiRules(AttackRules());
    play.rules2 = WriteAiRules(FleeRules());
    const int guard = play.Guard("見張り", {0, 0, -6}, 0);
    const int mate = play.Guard("仲間", {6, 0, -6}, 0);
    Get<space3d::Transform>(play.scene, mate).rotation = {0, 180, 0};  // (後ろ向き: 自分では見えない)
    // 村人: まわり全部が見え、チームは別・知らせない・逃げるルール。
    const int villager = play.Guard("村人", {0, 0, 5}, 0);
    Get<AiSenses>(play.scene, villager).team = "村";
    Get<AiSenses>(play.scene, villager).sightAngle = 360;
    Get<AiBrain>(play.scene, villager).rules = AssetRef{kRules2Guid};
    const int player = play.Put3D("プレイヤー", {0, 0, -2}, "Player");

    play.Seconds(0.3f);
    CHECK(play.StateOf(guard) == "攻撃" && play.StateOf(mate) == "攻撃" && play.StateOf(villager) == "逃げる");
    CHECK(play.BoardOf(mate).alerted && !play.BoardOf(mate).seen);
    // 見張り: 近づいて (4 → 2 の中) 止まり、合図。
    play.Seconds(2.f);
    CHECK(Dist(play.At(guard), play.At(player)) < 2.3f && play.BoardOf(guard).arrived);
    const int attacks = play.Count(kAttackEvent, guard);
    CHECK(attacks >= 2 && attacks <= 5);
    bool withTarget = false;
    for (const auto& e : play.events) withTarget = withTarget || (e.name == std::string(kAttackEvent) && e.target == guard && e.entity == player && e.text == "攻撃");
    CHECK(withTarget);
    int signals = 0;
    for (const auto& [id, trigger] : gSignals) signals += id == guard && trigger == "swing" ? 1 : 0;
    CHECK(signals == attacks);
    // 止まっている: 1 秒で動かない。合図は 0.5 秒ごと。
    const Vec3 stand = play.At(guard);
    play.Seconds(1.f);
    CHECK(Dist(play.At(guard), stand) < 0.2f);
    const int more = play.Count(kAttackEvent, guard) - attacks;
    CHECK(more >= 1 && more <= 3);
    // 向く: 相手が少し横 (視界の中・届く距離の中) へ動くと、そちらを向く。
    const space3d::Mat4 m0 = space3d::LocalMatrix(Get<space3d::Transform>(play.scene, guard));
    const Vec3 g = play.At(guard), f0 = space3d::TransformPoint(m0, {0, 0, 1});
    const Vec3 fwd{f0.x - g.x, 0, f0.z - g.z}, right{fwd.z, 0, -fwd.x};
    const Vec3 side{g.x + fwd.x * 1.3f + right.x * 0.9f, 0, g.z + fwd.z * 1.3f + right.z * 0.9f};
    Get<space3d::Transform>(play.scene, player).position = side;
    play.Seconds(0.5f);
    const space3d::Mat4 m1 = space3d::LocalMatrix(Get<space3d::Transform>(play.scene, guard));
    const Vec3 g1 = play.At(guard), f1 = space3d::TransformPoint(m1, {0, 0, 1});
    const Vec3 want{side.x - g1.x, 0, side.z - g1.z};
    CHECK(Dot({f1.x - g1.x, 0, f1.z - g1.z}, want) / std::sqrt(Dot(want, want)) > 0.97f);
    // 仲間: 知らされた所へ来る (着く前に見えて、合図も送る)。
    CHECK(Dist(play.At(mate), {6, 0, -6}) > 2.f);
    // 村人: 相手から離れる距離 (9) まで離れて止まる。
    CHECK(Dist(play.At(villager), play.At(player)) > 8.f);
    CHECK(play.BoardOf(villager).arrived || !play.BoardOf(villager).aware);
}
