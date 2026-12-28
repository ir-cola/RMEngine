// 当たる相手を選ぶ (衝突のレイヤー。docs/NEXT_DESIGN.md 20-1) のテスト: 表 (純粋)・物どうし・Play 中の差し替え (眠っている物を
// 起こす)・トリガー (速く通り過ぎる物も)・光線 / 球 / 重なりの印・キャラクター・MoveTo・2D・ほかのプラグインの動かない形・
// ゲームの設定から物理まで (保存と読み込みも)・スクリプトの部分 版 10。乗り物は TestVehicles、ラグドールは TestRagdoll。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"
#include "rm_engine/physics/runtime/CollisionLayers.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/physics/runtime/ScriptPhysics.h"
#include "rm_engine/physics/runtime/StaticShapes.h"
#include "rm_engine/physics/runtime/sdk/RMPhysicsAbi.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::physics;
using game_production::HookCall;
using game_production::Scene;

namespace {

constexpr float kStep = 1.f / 60.f;
const Vec3 kGravity{0, -9.81f, 0};
const std::vector<std::string> kNames{"Player", "Enemy", "Bullet", "Glass"};  // (1, 2, 3, 4)

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }

Scene NewScene() {
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<Rigidbody>(),
                         &reflect::TypeOf<Collider>(), &reflect::TypeOf<Collider2D>(), &reflect::TypeOf<Character>()});
    return s;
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

int Box(Scene& s, const char* layer, Vec3 at, Vec3 size, std::optional<Motion> motion = {}) {
    const int id = s.Create(layer);
    s.Find(id)->data.layer = layer;
    Add<space3d::Transform>(s, id).position = at;
    Add<Collider>(s, id).size = size;
    if (motion) Add<Rigidbody>(s, id).motion = *motion;
    return id;
}
Vec3 At(Scene& s, int id) { return Get<space3d::Transform>(s, id).position; }

CollisionLayers Apart(std::string a, std::string b) {
    CollisionLayers l;
    SetLayersApart(l, a, b, true);
    return l;
}

void Run(PhysicsWorld& w, Scene& s, int steps, std::vector<HookCall>* hooks = nullptr, const RuntimeRegistry* registry = nullptr) {
    for (int i = 0; i < steps; ++i) w.Step(s, kStep, kGravity, hooks, nullptr, registry);
}
int Count(const std::vector<HookCall>& hooks, int entity, int hook) {
    return static_cast<int>(std::count_if(hooks.begin(), hooks.end(), [&](const HookCall& h) { return h.entity == entity && h.hook == hook; }));
}

}  // namespace

// --- 表 (純粋) ---------------------------------------------------------------------------------

RM_TEST(CollisionLayers_TableFromNames) {
    CHECK(MakeCollisionTable(kNames, {}) == CollisionTable{});  // 何も書かなければ全部当たる
    CollisionLayers l = Apart("Enemy", "Bullet");
    SetLayersApart(l, "Bullet", "Enemy", true);  // (逆の順でも同じ組: 増えない)
    CHECK(l.apart.size() == 1 && LayersApart(l, "Bullet", "Enemy") && !LayersApart(l, "Enemy", "Enemy"));
    SetLayersApart(l, "", "Player", true);
    SetLayersApart(l, "Enemy", "Enemy", true);
    SetLayersApart(l, "Gone", "Player", true);  // 一覧に無い名前: 表には出ない (既定の組にもならない)
    const CollisionTable t = MakeCollisionTable(kNames, l);
    CHECK(!t.Collides(2, 3) && !t.Collides(3, 2) && t.Collides(1, 3) && t.Collides(3, 3));
    CHECK(!t.Collides(0, 1) && !t.Collides(1, 0) && t.Collides(0, 0) && !t.Collides(2, 2) && t.Collides(1, 1));
    // 名前で持つ: 一覧を並べ替えても同じ組。
    const CollisionTable moved = MakeCollisionTable({"Bullet", "Player", "Enemy"}, Apart("Enemy", "Bullet"));
    CHECK(!moved.Collides(1, 3) && moved.Collides(2, 3));
    SetLayersApart(l, "Enemy", "Bullet", false);
    CHECK(!LayersApart(l, "Bullet", "Enemy") && l.apart.size() == 3);
    // 番号: 既定・一覧に無い名前は 0、32 番からも 0。
    CHECK(CollisionLayerOf(kNames, "") == 0 && CollisionLayerOf(kNames, "Bullet") == 3 && CollisionLayerOf(kNames, "Gone") == 0);
    std::vector<std::string> many;
    for (int i = 1; i <= 40; ++i) many.push_back("L" + std::to_string(i));
    CHECK(CollisionLayerOf(many, "L31") == 31 && CollisionLayerOf(many, "L32") == 0);
    CHECK(MakeCollisionTable(many, Apart("L31", "L32")) == CollisionTable{} && !MakeCollisionTable(many, Apart("L31", "L1")).Collides(1, 31));
}

// --- 物どうし ----------------------------------------------------------------------------------

RM_TEST(CollisionLayers_BodiesPassOrStop) {
    Scene s = NewScene();
    Box(s, "Enemy", {0, 0, 0}, {20, 1, 20});
    const int bullet = Box(s, "Bullet", {-2, 2, 0}, {1, 1, 1}, Motion::Dynamic);
    const int player = Box(s, "Player", {2, 2, 0}, {1, 1, 1}, Motion::Dynamic);
    PhysicsWorld w;
    w.SetLayers(kNames, Apart("Enemy", "Bullet"));
    std::vector<HookCall> hooks;
    Run(w, s, 120, &hooks);
    CHECK(At(s, bullet).y < -5 && Near(At(s, player).y, 1, 0.05f));
    CHECK(Count(hooks, bullet, RM_HOOK_HIT) == 0 && Count(hooks, player, RM_HOOK_HIT) == 1);
}

// 眠っている物: 物の「レイヤー」か表が変わったら起きて、調べ直す。離れた知らせも来る。床の側を変えても同じ。
RM_TEST(CollisionLayers_ChangeWhilePlayingWakes) {
    for (int how = 0; how < 3; ++how) {
        Scene s = NewScene();
        const int floor = Box(s, "Enemy", {0, 0, 0}, {20, 1, 20});
        const int box = Box(s, "Player", {0, 1.02f, 0}, {1, 1, 1}, Motion::Dynamic);
        PhysicsWorld w;
        w.SetLayers(kNames, Apart("Enemy", "Bullet"));
        std::vector<HookCall> hooks;
        Run(w, s, 180, &hooks);
        CHECK(w.Sleeping(box).value_or(false) && Near(At(s, box).y, 1, 0.05f));
        if (how == 0) s.Find(box)->data.layer = "Bullet";
        if (how == 1) w.SetLayers(kNames, Apart("Enemy", "Player"));
        if (how == 2) {
            w.SetLayers(kNames, Apart("Glass", "Player"));
            s.Find(floor)->data.layer = "Glass";
        }
        Run(w, s, 60, &hooks);
        CHECK(At(s, box).y < -2);
        CHECK(Count(hooks, box, RM_HOOK_COLLISION_EXIT) == 1);
    }
}

// トリガーも表のとおり (1 刻みで通り過ぎる速い物も)。
RM_TEST(CollisionLayers_Triggers) {
    for (const float speed : {5.f, 400.f}) {
        Scene s = NewScene();
        const int zone = Box(s, "Enemy", {0, 0, 0}, {0.5f, 4, 40});
        Get<Collider>(s, zone).trigger = true;
        const int hit = Box(s, "Player", {-3, 0, -5}, {0.4f, 0.4f, 0.4f}, Motion::Dynamic);
        const int pass = Box(s, "Bullet", {-3, 0, 5}, {0.4f, 0.4f, 0.4f}, Motion::Dynamic);
        PhysicsWorld w;
        w.SetLayers(kNames, Apart("Enemy", "Bullet"));
        for (const int id : {hit, pass}) {
            Get<Rigidbody>(s, id).gravityScale = 0;
            w.SetVelocity(s, id, {speed, 0, 0});
        }
        std::vector<HookCall> hooks;
        Run(w, s, 90, &hooks);
        CHECK(Count(hooks, hit, RM_HOOK_TRIGGER_ENTER) == 1 && Count(hooks, hit, RM_HOOK_TRIGGER_EXIT) == 1);
        CHECK(Count(hooks, pass, RM_HOOK_TRIGGER_ENTER) == 0 && Count(hooks, pass, RM_HOOK_TRIGGER_EXIT) == 0);
    }
}

// 光線・球・重なりの印と、物を壁の手前まで動かす (MoveTo)。
RM_TEST(CollisionLayers_QueriesTakeAMask) {
    Scene s = NewScene();
    const int glass = Box(s, "Glass", {5, 0, 0}, {1, 4, 4});
    const int wall = Box(s, "", {10, 0, 0}, {1, 4, 4});
    const int enemy = Box(s, "Enemy", {0, 0, 0}, {1, 1, 1}, Motion::Kinematic);
    PhysicsWorld w;
    w.SetLayers(kNames, Apart("Enemy", "Glass"));
    Run(w, s, 1);
    const uint32_t onlyGlass = 1u << 4, notGlass = ~onlyGlass;
    const Vec3 from{2, 0, 0}, x{1, 0, 0};
    CHECK(w.Raycast(from, x, 50)->entity == glass && w.Raycast(from, x, 50, 0, notGlass)->entity == wall);
    CHECK(w.Raycast({20, 0, 0}, {-1, 0, 0}, 50, 0, onlyGlass)->entity == glass && !w.Raycast(from, x, 50, 0, 1u << 2));
    CHECK(w.SphereCast(from, x, 0.2f, 50)->entity == glass && w.SphereCast(from, x, 0.2f, 50, 0, notGlass)->entity == wall);
    CHECK((w.OverlapSphere({5, 0, 0}, 20) == std::vector<int>{glass, wall, enemy}));
    CHECK((w.OverlapSphere({5, 0, 0}, 20, 0, false, onlyGlass | 1u) == std::vector<int>{glass, wall}));
    CHECK(w.LayersHitBy(s, enemy) == notGlass && w.LayersHitBy(s, wall) == kAllLayers);
    const PhysicsWorld::MoveResult r = w.MoveTo(s, enemy, {20, 0, 0});  // (ガラスは通り抜け、壁で止まる)
    CHECK(r.moved && r.hit && r.hit->entity == wall && Near(r.position.x, 9, 0.05f));
}

RM_TEST(CollisionLayers_CharacterPassesAndStands) {
    Scene s = NewScene();
    Box(s, "", {0, -0.5f, 0}, {40, 1, 40});
    Box(s, "Glass", {2, 1, 0}, {0.5f, 2, 40});
    Box(s, "Enemy", {4, 1, 0}, {0.5f, 2, 40});
    const int ch = s.Create("プレイヤー");
    s.Find(ch)->data.layer = "Player";
    Add<space3d::Transform>(s, ch).position = {0, 0.1f, 0};
    Add<Character>(s, ch);
    const int ball = Box(s, "Bullet", {0, 5, 6}, {0.4f, 0.4f, 0.4f}, Motion::Dynamic);
    PhysicsWorld w;
    CollisionLayers l = Apart("Player", "Glass");
    SetLayersApart(l, "Player", "Bullet", true);
    w.SetLayers(kNames, l);
    std::vector<HookCall> hooks;
    Run(w, s, 30, &hooks);
    CHECK(w.Grounded(ch));
    w.Move(s, ch, {3, 0, 0});
    Run(w, s, 180, &hooks);
    CHECK(At(s, ch).x > 3 && At(s, ch).x < 3.75f);  // ガラスは通り抜け、次の壁で止まる
    // 体の内側の物体 (弾が当たる相手) のレイヤーも: 弾は当たらない。レイヤーを変えると当たる。
    auto shoot = [&] {
        Get<space3d::Transform>(s, ball).position = {At(s, ch).x, 1, 3};
        Run(w, s, 1);  // (位置を書いた = 瞬間移動は、速さを 0 にする)
        w.SetVelocity(s, ball, {0, 0, -10});
        hooks.clear();
        Run(w, s, 40, &hooks);
        return Count(hooks, ch, RM_HOOK_HIT);
    };
    CHECK(shoot() == 0 && At(s, ball).z < -2);
    s.Find(ch)->data.layer = "Enemy";
    Run(w, s, 1);
    CHECK(shoot() >= 1);
}

RM_TEST(CollisionLayers_TwoDUsesTheSameTable) {
    Scene s = NewScene();
    auto box = [&](const char* layer, Vec2 at, Vec2 size, bool moves) {
        const int id = s.Create(layer);
        s.Find(id)->data.layer = layer;
        Add<space2d::Transform2D>(s, id).position = at;
        Add<Collider2D>(s, id).size = size;
        if (moves) Add<Rigidbody>(s, id);
        return id;
    };
    box("Enemy", {0, 0}, {20, 1}, false);
    const int bullet = box("Bullet", {-2, 2}, {1, 1}, true), player = box("Player", {2, 2}, {1, 1}, true);
    PhysicsWorld w;
    w.SetLayers(kNames, Apart("Enemy", "Bullet"));
    Run(w, s, 120);
    CHECK(Get<space2d::Transform2D>(s, bullet).position.y < -5);
    CHECK(Near(Get<space2d::Transform2D>(s, player).position.y, 1, 0.05f));
}

// ほかのプラグインの動かない形 (タイルマップ・地形の口): 持ち主のレイヤー。載せ直さない持ち主 (changesOnly) も差し替わる。
RM_TEST(CollisionLayers_StaticPiecesTakeTheOwnersLayer) {
    struct Source final : StaticShapeSource {
        int owner = 0;
        bool changesOnly = false;
        std::shared_ptr<StaticGeometry> geometry = std::make_shared<StaticGeometry>();
        void Collect(const Scene&, const game_production::AssetAccess*, std::vector<StaticOwner>& out) override {
            StaticOwner o;
            o.entity = owner;
            o.positionOnly = o.changesOnly = changesOnly;
            if (!changesOnly) o.pieces.push_back({1, 1, geometry});
            out.push_back(std::move(o));
        }
    };
    static Source* made = nullptr;
    static const StaticShapesInfo info{[]() -> std::unique_ptr<StaticShapeSource> {
        auto src = std::make_unique<Source>();
        made = src.get();
        return src;
    }};
    RuntimeRegistry registry;
    registry.Contribute(kStaticShapesPoint, info);
    Scene s = NewScene();
    const int owner = s.Create("地形");
    Add<space3d::Transform>(s, owner);
    PhysicsWorld w;
    w.SetLayers(kNames, Apart("Enemy", "Bullet"));
    Run(w, s, 1, nullptr, &registry);
    CHECK(made != nullptr);
    if (!made) return;
    made->owner = owner;
    made->geometry->capsules.push_back({{0, 0, 0}, 1.f, 0.5f});
    Run(w, s, 1, nullptr, &registry);
    const auto hits = [&](uint32_t layers) { return w.Raycast({-5, 0, 0}, {1, 0, 0}, 20, 0, layers).has_value(); };
    CHECK(hits(1u) && !hits(1u << 2));
    s.Find(owner)->data.layer = "Enemy";
    Run(w, s, 1, nullptr, &registry);
    CHECK(!hits(1u) && hits(1u << 2));
    made->changesOnly = true;
    Run(w, s, 1, nullptr, &registry);
    s.Find(owner)->data.layer = "Bullet";
    Run(w, s, 1, nullptr, &registry);
    CHECK(w.StaticPieces() == 1 && !hits(1u << 2) && hits(1u << 3));
}

// --- ゲームの設定から ------------------------------------------------------------------------------

RM_TEST(CollisionLayers_FromTheGameSettings) {
    game_production::GameSettings settings;
    settings.parts.SetTypes({&reflect::TypeOf<CollisionLayers>()});
    settings.layers = kNames;
    *settings.parts.Get<CollisionLayers>() = Apart("Enemy", "Bullet");
    game_production::GameSettings again;
    again.parts.SetTypes({&reflect::TypeOf<CollisionLayers>()});
    game_production::LoadGameSettings(again, game_production::SaveGameSettings(settings, nullptr));
    CHECK(LayersApart(*again.parts.Get<CollisionLayers>(), "Bullet", "Enemy"));

    Scene s = NewScene();
    s.SetSettingTypes({&reflect::TypeOf<PhysicsSettings>()});
    Box(s, "Enemy", {0, 0, 0}, {20, 1, 20});
    const int bullet = Box(s, "Bullet", {0, 1.5f, 0}, {1, 1, 1}, Motion::Dynamic);
    static const game_production::SystemInfo kPhysics{"物理", game_production::SystemPhase::Fixed, 0, &RunPhysics};
    static const game_production::SystemInfo* list[] = {&kPhysics};
    game_production::SystemRunner runner;
    runner.SetSystems(list);
    runner.SetSettings(&again);
    for (int i = 0; i < 30; ++i) runner.Advance(s, kStep, kStep);
    CHECK(At(s, bullet).y < 0.6f);
    // Play 中に設定の窓で変えた: 次の刻みから。
    Get<space3d::Transform>(s, bullet).position = {0, 1.5f, 0};
    again.parts.Get<CollisionLayers>()->apart.clear();
    for (int i = 0; i < 120; ++i) runner.Advance(s, kStep, kStep);
    CHECK(Near(At(s, bullet).y, 1, 0.05f));
}

RM_TEST(CollisionLayers_ScriptTable) {
    Scene s = NewScene();
    const int glass = Box(s, "Glass", {5, 0, 0}, {1, 4, 4});
    const int wall = Box(s, "", {10, 0, 0}, {1, 4, 4});
    PhysicsWorld& w = WorldOf(s);
    w.SetLayers(kNames, Apart("Glass", "Player"));
    Run(w, s, 1);
    game_production::ScriptWorld world;
    world.scene = &s;
    world.layers = &kNames;
    int warnings = 0;
    world.log = [&](int level, std::string_view) { warnings += level == 1; };
    const auto* api = static_cast<const RmPhysicsApi10*>(ScriptPhysicsPart10().table);
    CHECK(api->layerMask(&world, "") == 1u && api->layerMask(&world, "Glass") == 1u << 4 && warnings == 0);
    CHECK(api->layerMask(&world, "Glas") == 0 && api->layerMask(&world, "Glas") == 0 && warnings == 1);  // (知らせるのは 1 度)
    CHECK(api->layersHitBy(&world, static_cast<uint64_t>(glass)) == ~(1u << 1));
    const float o[3] = {0, 0, 0}, d[3] = {1, 0, 0};
    RmRayHit hit{};
    int32_t material = 0;
    char name[8];
    uint32_t length = 0;
    CHECK(api->raycastLayers(&world, o, d, 50, 0, ~(1u << 4), &hit, &material, name, 8, &length) == 1 && hit.entity == static_cast<uint64_t>(wall));
    CHECK(api->v9.v8.raycastMaterial(&world, o, d, 50, 0, &hit, &material, name, 8, &length) == 1 && hit.entity == static_cast<uint64_t>(glass));
    CHECK(api->sphereCastLayers(&world, o, d, 0.2f, 50, 0, 1u, &hit) == 1 && hit.entity == static_cast<uint64_t>(wall));
    uint64_t found[4];
    CHECK(api->overlapSphereLayers(&world, o, 50, 0, 0, 1u << 4, found, 4) == 1 && found[0] == static_cast<uint64_t>(glass));
}
