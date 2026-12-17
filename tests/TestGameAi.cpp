// ゲームの AI (plugins/rm_engine/game_ai。docs/GAME_AI.md): 気づく計算 (視界の距離と角度・扇の縁・音の届く距離・覚えている時間・
// 黒板の名前・相手の選び方・見る番のずらし)、Play と同じ道 (登録したシステムを SystemRunner で物理と一緒に進める) で 3D と 2D の
// 目と耳 (見える・壁に隠れる・後ろは見えない・音で気づく・忘れる・イベント)、スクリプトの表 (RMAI.h)。

#include "Test.h"

#include "core/RuntimeRegistry.h"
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
    // 知らされた (A3 の口)。
    Board al;
    Alert(al, 5, {4, 0, 4});
    CHECK(al.aware && al.alerted && al.target == 5 && Near(al.known.z, 4));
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
    CHECK(std::string(part.name) == RM_PART_AI && part.version == RM_PART_AI_VERSION);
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
