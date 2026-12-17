// チェックポイントのテスト (game_production/runtime/Checkpoint。docs/NEXT_DESIGN.md 19-2): 箱の計算 (向き・大きさ・2D の回転)・
// 戻る場所にする決まり (順番)・通る / 戻す / イベント・別のシーンと「通った時に戻す」(シーンを頼み、切り替えた後で置く)・
// 自動でセーブ・スクリプトの API (サービスを通る)。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/Checkpoint.h"
#include "rm_engine/game_production/runtime/Globals.h"
#include "rm_engine/game_production/runtime/Id.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Register.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"
#include "rm_engine/game_x_2d/runtime/Id.h"
#include "rm_engine/game_x_2d/runtime/Register.h"
#include "rm_engine/game_x_3d/runtime/Id.h"
#include "rm_engine/game_x_3d/runtime/Register.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <Windows.h>

#include <cmath>
#include <filesystem>
#include <string>

using namespace rm;
using namespace rm::game_production;

namespace {

namespace fs = std::filesystem;

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }

template <class T>
T* Part(Scene& s, int id) {
    SceneEntity* e = s.Find(id);
    Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}

struct Plugins {
    RuntimeRegistry registry;
    Plugins() {
        registry.BeginPlugin(game_production::kPluginId.Id());
        game_production::RegisterRuntime(registry);
        registry.EndPlugin();
        registry.BeginPlugin(game_x_3d::kPluginId.Id());
        game_x_3d::RegisterRuntime(registry);
        registry.EndPlugin();
        registry.BeginPlugin(game_x_2d::kPluginId.Id());
        game_x_2d::RegisterRuntime(registry);
        registry.EndPlugin();
    }
};

void Types(Scene& s) {
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<Checkpoint>()}, {});
}

// 3D の物 (位置・回転)。
int Make3D(Scene& s, const char* name, Vec3 at, Vec3 turn = {0, 0, 0}, const char* tag = "") {
    const int id = s.Create(name);
    s.AddComponent(id, reflect::TypeOf<space3d::Transform>());
    Part<space3d::Transform>(s, id)->position = at;
    Part<space3d::Transform>(s, id)->rotation = turn;
    s.Find(id)->data.tag = tag;
    return id;
}
int MakeCheckpoint(Scene& s, const char* name, Vec3 at, Vec3 turn, int order, CheckpointWorld world = CheckpointWorld::Keep) {
    const int id = Make3D(s, name, at, turn);
    s.AddComponent(id, reflect::TypeOf<Checkpoint>());
    Part<Checkpoint>(s, id)->order = order;
    Part<Checkpoint>(s, id)->world = world;
    return id;
}
void MoveTo(Scene& s, int id, Vec3 at) { Part<space3d::Transform>(s, id)->position = at; }
Vec3 At(Scene& s, int id) { return Part<space3d::Transform>(s, id)->position; }

size_t CountEvents(const ScriptWorld& w, const char* name, int target) {
    size_t n = 0;
    for (const QueuedEvent& e : w.events) n += e.name == name && e.target == target ? 1 : 0;
    return n;
}

}  // namespace

RM_TEST(Checkpoint_BoxAndRules) {
    // 向きの無い箱: 大きさの半分まで中 (縁も中)。
    Pose p;
    p.position = {10, 0, 0};
    CheckpointBox b = MakeCheckpointBox(p, {1, 1, 1}, {4, 2, 1});
    CHECK(InsideCheckpointBox(b, {12, 1, 0.5f}) && !InsideCheckpointBox(b, {12.1f, 0, 0}) && !InsideCheckpointBox(b, {10, 0, 0.6f}));
    // 物の大きさを掛ける (向きは問わない)。
    b = MakeCheckpointBox(p, {-2, 1, 1}, {4, 2, 1});
    CHECK(InsideCheckpointBox(b, {13.9f, 0, 0}) && !InsideCheckpointBox(b, {14.1f, 0, 0}));
    // 横を向いた物: 長い辺が前の向きに沿う。
    p.position = {0, 0, 0};
    p.forward = {1, 0, 0};
    b = MakeCheckpointBox(p, {1, 1, 1}, {4, 2, 1});
    CHECK(InsideCheckpointBox(b, {0, 0, 1.9f}) && !InsideCheckpointBox(b, {1.9f, 0, 0}));
    // 2D: 回転 (度) で回る。z は見ない (0)。
    Pose flat;
    b = MakeCheckpointBox(flat, {1, 1, 1}, {4, 2, 2}, 90);
    CHECK(InsideCheckpointBox(b, {0, 1.9f, 0}) && !InsideCheckpointBox(b, {1.9f, 0, 0}));
    // 数でない位置は外。
    CHECK(!InsideCheckpointBox(b, {std::nanf(""), 0, 0}));
    // 戻る場所にする決まり。
    CHECK(CheckpointTakes(false, false, 0, -5));
    CHECK(!CheckpointTakes(true, true, 0, 0));      // 今のものをもう一度通っても何もしない
    CHECK(CheckpointTakes(true, false, 1, 1));      // 同じ順番: 後に通った方
    CHECK(!CheckpointTakes(true, false, 2, 1));     // 前に戻っても上書きしない
    // 戻す形: 位置はチェックポイント、回転は選ぶ、大きさはそのまま。
    const GhostPose cp{{1, 2, 3}, {0, 90, 0}, {5, 5, 5}};
    const GhostPose now{{9, 9, 9}, {0, 0, 30}, {2, 2, 2}};
    CHECK(RespawnPose(cp, now, true) == (GhostPose{{1, 2, 3}, {0, 90, 0}, {2, 2, 2}}));
    CHECK(RespawnPose(cp, now, false) == (GhostPose{{1, 2, 3}, {0, 0, 30}, {2, 2, 2}}));
}

RM_TEST(Checkpoint_PassRespawnAndOrder) {
    Plugins plugins;
    Scene s;
    Types(s);
    const int a = MakeCheckpoint(s, "A", {0, 0, 0}, {0, 90, 0}, 0);
    const int b = MakeCheckpoint(s, "B", {20, 0, 0}, {0, 0, 0}, 1);
    const int hero = Make3D(s, "hero", {50, 0, 0}, {0, 0, 0}, "Player");
    const int rock = Make3D(s, "rock", {0, 0, 0}, {0, 0, 0}, "Rock");  // 別のタグ: 通らない
    (void)rock;
    ScriptWorld w;
    w.registry = &plugins.registry;
    w.scene = &s;
    CheckpointState st;
    st.Frame(s, w);
    CHECK(!st.Current() && w.events.empty() && !st.Respawn(w, hero));  // まだ通っていない
    // A に入る: 戻る場所になり、A と通った物にイベント。
    MoveTo(s, hero, {0.5f, 0, 0.5f});
    st.Frame(s, w);
    CHECK(st.Current() && st.Current()->entity == a && st.Current()->name == "A" && st.CurrentEntity(w) == a);
    CHECK(CountEvents(w, "CheckpointReached", a) == 1 && CountEvents(w, "CheckpointReached", hero) == 1);
    CHECK(w.events[0].entity == hero && w.events[0].sender == a && w.events[0].text == "A");
    w.events.clear();
    // 中にいる間は何度も通らない。
    st.Frame(s, w);
    CHECK(w.events.empty());
    // 戻す: 位置は A、回転も A (向きも戻す)。速さの部品は無い。
    MoveTo(s, hero, {7, 3, 0});
    Part<space3d::Transform>(s, hero)->scale = {2, 2, 2};
    CHECK(st.Respawn(w, hero));
    CHECK(Near(At(s, hero).x, 0) && Near(At(s, hero).y, 0) && Near(At(s, hero).z, 0));
    CHECK(Near(Part<space3d::Transform>(s, hero)->rotation.y, 90) && Near(Part<space3d::Transform>(s, hero)->scale.x, 2));
    CHECK(CountEvents(w, "Respawned", hero) == 1 && w.events.back().entity == a);
    w.events.clear();
    // 戻った所は A の中: 今のものなので何もしない。
    st.Frame(s, w);
    CHECK(w.events.empty() && st.Current()->entity == a);
    // B (順番 1) を通る → B。A (順番 0) に戻っても B のまま。
    MoveTo(s, hero, {20, 0, 0});
    st.Frame(s, w);
    CHECK(st.Current()->entity == b);
    MoveTo(s, hero, {0, 0, 0});
    st.Frame(s, w);
    CHECK(st.Current()->entity == b);
    // 無効にしたチェックポイントは通れない。
    st.Clear();
    CHECK(!st.Current());
    MoveTo(s, hero, {50, 0, 0});
    st.Frame(s, w);
    s.Find(a)->data.active = false;
    MoveTo(s, hero, {0, 0, 0});
    st.Frame(s, w);
    CHECK(!st.Current());
}

RM_TEST(Checkpoint_OtherSceneAndRestore) {
    Plugins plugins;
    ScriptWorld w;
    w.registry = &plugins.registry;
    w.sceneNames = {"Stage1", "Stage2"};
    w.sceneIndex = 0;
    {
        // 別のシーンのチェックポイント: そのシーンを頼み、切り替えた後の Frame で同じタグの物を置く。
        Scene s;
        Types(s);
        MakeCheckpoint(s, "Gate", {5, 0, 5}, {0, 60, 0}, 0);
        const int hero = Make3D(s, "hero", {5, 0, 5}, {0, 0, 0}, "Player");
        w.scene = &s;
        CheckpointState st;
        st.Frame(s, w);
        CHECK(st.Current() && st.Current()->scene == 0);
        w.sceneIndex = 1;  // (Stage2 に来た)
        CHECK(st.CurrentEntity(w) == 0);
        CHECK(st.Respawn(w, hero) && w.sceneAsked == 0 && !w.worldAsked.IsObject());
        // 切り替えた (読み直した Stage1。戻す物の id は変わってもタグで見つける)。
        Scene again;
        Types(again);
        Make3D(again, "other", {0, 0, 0});
        Make3D(again, "other2", {0, 0, 0});
        const int hero2 = Make3D(again, "hero", {-9, 0, 0}, {0, 0, 0}, "Player");
        w.sceneIndex = 0;
        w.sceneAsked = -1;
        w.transition = {};
        w.events.clear();
        st.SceneSwitched();
        st.Frame(again, w);
        CHECK(hero2 != hero);
        CHECK(Near(At(again, hero2).x, 5) && Near(At(again, hero2).z, 5));
        CHECK(Near(Part<space3d::Transform>(again, hero2)->rotation.y, 60));
        CHECK(CountEvents(w, "Respawned", hero2) == 1);
    }
    {
        // 通った時に戻す: 通った時の世界を覚え、Respawn は ReadWorld と同じ道でシーンを頼む。
        Scene s;
        Types(s);
        const int cp = MakeCheckpoint(s, "Flag", {0, 0, 0}, {0, 0, 0}, 0, CheckpointWorld::Restore);
        const int hero = Make3D(s, "hero", {0, 0, 0}, {0, 0, 0}, "Player");
        w.scene = &s;
        w.sceneIndex = 0;
        w.events.clear();
        CheckpointState st;
        st.Frame(s, w);
        CHECK(st.Current().has_value());
        if (!st.Current()) return;
        CHECK(st.Current()->restore && st.Current()->saved.Get(kWorldSaveKey).IsObject() && st.Current()->saved.Get("kind").AsString() == kSaveKind);
        MoveTo(s, hero, {30, 0, 0});
        CHECK(st.Respawn(w, hero) && w.sceneAsked == 0 && w.worldAsked.IsObject() && w.worldAskedScene == 0);
        CHECK(Near(At(s, hero).x, 30));  // (置くのは切り替えた後)
        // 切り替えの途中にもう一度頼んでも捨てる。
        CHECK(!st.Respawn(w, hero));
        Scene again;
        Types(again);
        MakeCheckpoint(again, "Flag", {0, 0, 0}, {0, 0, 0}, 0, CheckpointWorld::Restore);
        const int hero2 = Make3D(again, "hero", {30, 0, 0}, {0, 0, 0}, "Player");
        CHECK(hero2 == hero);
        w.sceneAsked = -1;
        w.transition = {};
        w.worldAsked = {};
        w.events.clear();
        st.SceneSwitched();
        st.Frame(again, w);
        CHECK(Near(At(again, hero2).x, 0) && CountEvents(w, "Respawned", hero2) == 1);
        // 戻った所は今のチェックポイント: 覚え直さない (イベントも無い)。
        CHECK(CountEvents(w, "CheckpointReached", cp) == 0);
    }
}

RM_TEST(Checkpoint_AutoSaveAndScriptApi) {
    Plugins plugins;
    const fs::path folder = fs::temp_directory_path() / (L"rm_checkpoint_test_" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(folder, ec);
    Scene s;
    Types(s);
    const int cp = MakeCheckpoint(s, "Save", {0, 0, 0}, {0, 0, 0}, 0);
    Part<Checkpoint>(s, cp)->autoSave = true;
    Part<Checkpoint>(s, cp)->slot = "cp1";
    const int hero = Make3D(s, "hero", {9, 0, 0}, {0, 0, 0}, "Player");
    PlayServices services;
    services.Start(PlayHost{.registry = &plugins.registry, .silent = true});
    ScriptWorld w;
    w.registry = &plugins.registry;
    w.services = &services;
    w.saveFolder = folder;
    w.sceneNames = {"Main"};
    w.sceneIndex = 0;
    w.scene = &s;
    const auto* api = static_cast<const RmCheckpointApi*>(FindScriptApiPart(ScriptApiParts(plugins.registry), RM_PART_CHECKPOINT, RM_PART_CHECKPOINT_VERSION));
    CHECK(api && CheckpointStateOf(w));
    if (!api) return;
    PlayFrame f{s, 0, 1.0f / 60};
    f.world = &w;
    services.Frame(f);
    CHECK(api->reached(&w) == 0 && api->current(&w) == 0 && api->respawn(&w, static_cast<RmEntityId>(hero)) == 0);
    CHECK(!SaveExists(folder, "cp1"));
    MoveTo(s, hero, {0, 0, 0});
    services.Frame(f);
    CHECK(api->reached(&w) == 1 && api->current(&w) == static_cast<RmEntityId>(cp));
    CHECK(SaveExists(folder, "cp1"));
    std::string why;
    const auto doc = ReadSaveDoc(folder, "cp1", &why);
    CHECK(doc && doc->Get(kWorldSaveKey).IsObject());
    MoveTo(s, hero, {4, 0, 0});
    CHECK(api->respawn(&w, static_cast<RmEntityId>(hero)) == 1 && Near(At(s, hero).x, 0));
    api->clear(&w);
    CHECK(api->reached(&w) == 0);
    // 忘れた後、中にいるままでは通ったことにならない (入り直すと通る)。
    services.Frame(f);
    CHECK(api->reached(&w) == 0);
    MoveTo(s, hero, {9, 0, 0});
    services.Frame(f);
    MoveTo(s, hero, {0, 0, 0});
    services.Frame(f);
    CHECK(api->reached(&w) == 1);
    services.Stop();
    fs::remove_all(folder, ec);
}
