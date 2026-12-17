// ヒットストップと物ごとの時間の速さのテスト (game_production/runtime/LocalTime。docs/NEXT_DESIGN.md 19-1): 表の計算・親子・
// ゲームの時間で減る・スクリプトの API (時間の部分の版 2)・Tick の dt・回り続けるのシステム・震え (位置を戻す)・カメラの揺れの頼み。
// 物理の剛体とキャラクターは TestPhysics.cpp の Physics_World_HitStopFreezesAndResumes。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/LocalTime.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/Id.h"
#include "rm_engine/game_x_2d/runtime/Register.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/game_x_3d/runtime/Id.h"
#include "rm_engine/game_x_3d/runtime/Register.h"
#include "rm_engine/game_x_3d/runtime/Spin.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <cmath>
#include <limits>

using namespace rm;
using namespace rm::game_production;

namespace {

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

template <class T>
T* Part(Scene& s, int id) {
    SceneEntity* e = s.Find(id);
    Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}

struct Plugins {
    RuntimeRegistry registry;
    Plugins() {
        registry.BeginPlugin(game_x_3d::kPluginId.Id());
        game_x_3d::RegisterRuntime(registry);
        registry.EndPlugin();
        registry.BeginPlugin(game_x_2d::kPluginId.Id());
        game_x_2d::RegisterRuntime(registry);
        registry.EndPlugin();
    }
};

void Types(Scene& s) {
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Spin>(), &reflect::TypeOf<game_x_3d::Camera>(),
                         &reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_2d::Camera2D>()},
                        {&reflect::TypeOf<game_x_3d::Spin>()});
}

int Make(Scene& s, const char* name, std::initializer_list<const reflect::TypeDesc*> types, int parent = 0) {
    const int id = s.Create(name, parent);
    for (const reflect::TypeDesc* t : types) s.AddComponent(id, *t);
    return id;
}

}  // namespace

RM_TEST(LocalTime_StopScaleAndParents) {
    Scene s;
    const int hero = s.Create("hero");
    const int sword = s.Create("sword", hero);
    const int enemy = s.Create("enemy");
    LocalTimes t;
    CHECK(t.Empty() && t.ScaleOf(s, hero) == 1 && t.OwnScale(hero) == 1 && t.StopLeft(hero) == 0);
    // 物の速さは子にも掛かる (親と自分を掛ける)。
    t.SetScale(hero, 0.5f);
    t.SetScale(sword, 0.5f);
    CHECK(Near(t.ScaleOf(s, hero), 0.5f) && Near(t.ScaleOf(s, sword), 0.25f) && t.ScaleOf(s, enemy) == 1);
    t.SetScale(sword, 1);  // 1 に戻すと表から消える
    CHECK(t.Clocks().size() == 1 && Near(t.ScaleOf(s, sword), 0.5f));
    t.SetScale(hero, kNaN);  // 数でない: 1
    CHECK(t.Empty());
    t.SetScale(hero, 1000);
    CHECK(t.OwnScale(hero) == 100);  // (上限)
    t.SetScale(hero, -3);
    CHECK(t.OwnScale(hero) == 0 && t.ScaleOf(s, sword) == 0);
    t.SetScale(hero, 1);
    // ヒットストップ: その物と子が 0。長い方が勝つ。震えは強い方。
    t.HitStop(hero, 0.1f, 0.05f);
    CHECK(t.ScaleOf(s, hero) == 0 && t.ScaleOf(s, sword) == 0 && t.ScaleOf(s, enemy) == 1);
    t.HitStop(hero, 0.05f, 0.2f);
    CHECK(Near(t.StopLeft(hero), 0.1f) && Near(t.Clocks().at(hero).tremor, 0.2f));
    t.HitStop(hero, 0.3f);
    CHECK(Near(t.StopLeft(hero), 0.3f) && Near(t.Clocks().at(hero).stopTotal, 0.3f));
    // ゲームの時間で減り、終わると表から消える。
    t.Advance(s, 0.1f);
    CHECK(Near(t.StopLeft(hero), 0.2f) && t.ScaleOf(s, sword) == 0);
    t.Advance(s, 0);  // (止まっている時間: 減らない)
    t.Advance(s, kNaN);
    CHECK(Near(t.StopLeft(hero), 0.2f));
    t.Advance(s, 0.25f);
    CHECK(t.StopLeft(hero) == 0 && t.ScaleOf(s, sword) == 1 && t.Empty());
    // やめる (0 以下)・上限・使えない値。
    t.HitStop(enemy, 0.5f);
    t.HitStop(enemy, 0);
    CHECK(t.Empty());
    t.HitStop(enemy, 1e9f, 1e9f);
    CHECK(t.StopLeft(enemy) == kHitStopMaxSeconds && t.Clocks().at(enemy).tremor == kHitStopMaxTremor);
    t.HitStop(enemy, -1);
    t.HitStop(0, 1);  // (無い id)
    CHECK(t.Empty());
    // シーンから居なくなった物は、次の Advance で消える。止めている物の子が速さを持っていても、止めが勝つ。
    t.SetScale(sword, 2);
    t.HitStop(hero, 1);
    CHECK(t.ScaleOf(s, sword) == 0);
    const int roots[] = {hero};
    s.Delete(roots);
    t.Advance(s, 0.01f);
    CHECK(t.Empty());
}

RM_TEST(LocalTime_TremorAndCameraAsk) {
    // 震え: 強さの中に収まり、残りの割合で弱まり、時間で形が変わる。
    CHECK(TremorOffset(0, 1, 0.1f, 1).x == 0 && TremorOffset(1, 0, 0.1f, 1).x == 0);
    bool moved = false;
    for (int i = 0; i < 20; ++i) {
        const Vec3 o = TremorOffset(0.1f, 0.5f, i / 60.f, 3);
        CHECK(std::fabs(o.x) <= 0.05f + 1e-6f && std::fabs(o.z) <= 0.05f + 1e-6f && o.y == 0);
        moved = moved || std::fabs(o.x) > 0.01f;
    }
    CHECK(moved);
    LocalTimes t;
    t.AskCameraShake(0.2f, 0.1f);
    t.AskCameraShake(0.1f, 1.0f);  // (同じフレーム: 強い方)
    CHECK(t.ShakeAsk() && Near(t.ShakeAsk()->strength, 0.2f));
    t.AskCameraShake(kNaN, 1);
    t.AskCameraShake(1, 0);
    CHECK(Near(t.ShakeAsk()->strength, 0.2f));
    Scene s;
    t.Advance(s, 0.016f);  // (システムが受け取った後に捨てる)
    CHECK(!t.ShakeAsk());
}

// スクリプトの API (時間の部分の版 2): 物の速さ・ヒットストップ。版 1 もそのまま。
RM_TEST(LocalTime_ScriptApi) {
    Scene s;
    const int hero = s.Create("hero");
    const int sword = s.Create("sword", hero);
    ScriptWorld w;
    w.scene = &s;
    const RmApi api = MakeScriptApi(w);
    CHECK(api.part(api.ctx, RM_PART_TIME, RM_PART_TIME_VERSION) != nullptr);
    const auto* t = static_cast<const RmTimeApi2*>(api.part(api.ctx, RM_PART_TIME, RM_PART_TIME_VERSION2));
    CHECK(t != nullptr);
    if (!t) return;
    CHECK(t->v1.scale(&w) == 1 && t->localScale(&w, hero) == 1 && t->effectiveScale(&w, sword) == 1 && t->hitStopLeft(&w, hero) == 0);
    t->setLocalScale(&w, hero, 0.5f);
    CHECK(t->localScale(&w, hero) == 0.5f && t->localScale(&w, sword) == 1 && Near(t->effectiveScale(&w, sword), 0.5f));
    t->hitStop(&w, sword, 0.1f, 0.02f, 0.3f);
    CHECK(Near(t->hitStopLeft(&w, sword), 0.1f) && t->effectiveScale(&w, sword) == 0 && Near(t->effectiveScale(&w, hero), 0.5f));
    const LocalTimes* local = FindLocalTimes(s);
    CHECK(local && local->ShakeAsk() && Near(local->ShakeAsk()->strength, 0.3f));
    t->hitStop(&w, 999, 1, 0, 0);  // 無い物: 何もしない
    CHECK(t->hitStopLeft(&w, 999) == 0);
    t->hitStop(&w, sword, 0, 0, 0);  // やめる
    CHECK(t->hitStopLeft(&w, sword) == 0);
}

// 回り続ける (システム): 止めた物と子は回らない。ゆっくりの物は半分。全体の時間で減る (SystemRunner の最後)。
RM_TEST(LocalTime_SystemsUseOwnTime) {
    Plugins p;
    Scene s;
    Types(s);
    const int a = Make(s, "a", {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Spin>()});
    const int child = Make(s, "child", {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Spin>()}, a);
    const int slow = Make(s, "slow", {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Spin>()});
    const int free = Make(s, "free", {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Spin>()});
    for (const int id : {a, child, slow, free}) Part<game_x_3d::Spin>(s, id)->degreesPerSecond = {0, 100, 0};
    SystemRunner r;
    r.SetSystems(RegisteredSystems(p.registry));
    LocalTimes& t = LocalTimesOf(s);
    t.HitStop(a, 0.25f);
    t.SetScale(slow, 0.5f);
    r.Advance(s, 0.1, 0);
    CHECK(Part<space3d::Transform>(s, a)->rotation.y == 0 && Part<space3d::Transform>(s, child)->rotation.y == 0);
    CHECK(Near(Part<space3d::Transform>(s, slow)->rotation.y, 5, 1e-3f) && Near(Part<space3d::Transform>(s, free)->rotation.y, 10, 1e-3f));
    CHECK(Near(t.StopLeft(a), 0.15f));
    r.Advance(s, 0.2, 0);  // (0.15 秒で止め終わる: このフレームのシステムはまだ止めていた)
    CHECK(Part<space3d::Transform>(s, a)->rotation.y == 0 && t.StopLeft(a) == 0);
    r.Advance(s, 0.1, 0);
    CHECK(Near(Part<space3d::Transform>(s, a)->rotation.y, 10, 1e-3f) && Near(Part<space3d::Transform>(s, child)->rotation.y, 10, 1e-3f));
}

// 震え: 止めている間は位置をずらし (描く絵だけ)、次のフレームの初めに元の値そのままへ戻す。3D は横と奥、2D は横だけ。
RM_TEST(LocalTime_TremorMovesAndSettles) {
    Plugins p;
    Scene s;
    Types(s);
    const int a = Make(s, "a", {&reflect::TypeOf<space3d::Transform>()});
    const int flat = Make(s, "flat", {&reflect::TypeOf<space2d::Transform2D>()});
    const int still = Make(s, "still", {&reflect::TypeOf<space3d::Transform>()});
    Part<space3d::Transform>(s, a)->position = {1.25f, 2, 3};
    Part<space2d::Transform2D>(s, flat)->position = {7, 8};
    LocalTimes& t = LocalTimesOf(s);
    t.HitStop(a, 0.2f, 0.1f);
    t.HitStop(flat, 0.2f, 0.1f);
    t.HitStop(still, 0.2f, 0);  // 震えない
    bool movedA = false, movedFlat = false;
    for (int i = 0; i < 8; ++i) {
        t.Advance(s, 1 / 60.f);
        ApplyTremors(s, &p.registry);
        const Vec3 at = Part<space3d::Transform>(s, a)->position;
        const Vec2 f = Part<space2d::Transform2D>(s, flat)->position;
        CHECK(at.y == 2 && std::fabs(at.x - 1.25f) <= 0.1f + 1e-5f && std::fabs(at.z - 3) <= 0.1f + 1e-5f);
        CHECK(f.y == 8 && std::fabs(f.x - 7) <= 0.1f + 1e-5f);
        movedA = movedA || at.x != 1.25f;
        movedFlat = movedFlat || f.x != 7;
        CHECK(t.Nudged().size() == 2);
        ApplyTremors(s, &p.registry);  // (2 回呼んでも重ねない)
        CHECK(t.Nudged().size() == 2);
        SettleTremors(s, &p.registry);
        CHECK(Part<space3d::Transform>(s, a)->position.x == 1.25f && Part<space3d::Transform>(s, a)->position.z == 3);  // 元の値そのまま
        CHECK(Part<space2d::Transform2D>(s, flat)->position.x == 7);
    }
    CHECK(movedA && movedFlat);
    t.Advance(s, 1);
    ApplyTremors(s, &p.registry);  // (止め終わった: 震えない)
    CHECK(t.Nudged().empty() && Part<space3d::Transform>(s, a)->position.x == 1.25f);
}

// カメラの揺れの頼み: 今のゲームのカメラ (3D) だけが揺れ始める。
RM_TEST(LocalTime_HitStopShakesTheGameCamera) {
    Plugins p;
    Scene s;
    Types(s);
    const int cam = Make(s, "cam", {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Camera>()});
    const int other = Make(s, "other", {&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Camera>()});
    const int cam2 = Make(s, "cam2", {&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<game_x_2d::Camera2D>()});
    SystemRunner r;
    r.SetSystems(RegisteredSystems(p.registry));
    r.SetCamera(static_cast<uint64_t>(cam));
    LocalTimesOf(s).AskCameraShake(0.3f, 0.2f);
    r.Advance(s, 0.01, 0);
    CHECK(ShakeAmount(Part<game_x_3d::Camera>(s, cam)->shake) > 0.2f);
    CHECK(ShakeAmount(Part<game_x_3d::Camera>(s, other)->shake) == 0 && ShakeAmount(Part<game_x_2d::Camera2D>(s, cam2)->shake) == 0);
    CHECK(!LocalTimesOf(s).ShakeAsk());  // (受け取った後に捨てる: 次のフレームでまた揺らし始めない)
}
