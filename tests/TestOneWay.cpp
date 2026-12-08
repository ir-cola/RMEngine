// すり抜け (片側からだけ当たる。docs/ONE_WAY.md) のテスト:
//   決まり (純粋)・前のデータは上向き・上向きのコライダーに上から乗り下から抜ける・横向きの壁・持ち主を回すと向きも回る・
//   コライダー (2D)・上へ動くすり抜けの台に乗ったまま運ばれる・トリガーは片側を無視・2D のキャラクター (乗る・下から抜ける・
//   横向きの壁)・上下反転したすり抜け床のタイル (下からだけ当たる)・下に降りる (DropThrough)・スクリプトの API (版 4)。

#include "Test.h"

#include "base/Json.h"
#include "core/RuntimeRegistry.h"
#include "core/reflect/Data.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Systems.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"
#include "rm_engine/game_x_tilemap/runtime/TileLayer.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/Id.h"
#include "rm_engine/physics/runtime/OneWay.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/physics/runtime/Register.h"
#include "rm_engine/physics/runtime/Shapes.h"
#include "rm_engine/physics/runtime/StaticShapes.h"
#include "rm_engine/physics/runtime/sdk/RMPhysicsAbi.h"
#include "rm_engine/space2d/runtime/Transform2D.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/tilemap/runtime/TileCell.h"
#include "rm_engine/tilemap/runtime/Tileset.h"
#include "rm_engine/tilemap_x_physics/runtime/Register.h"
#include "rm_engine/tilemap_x_physics/runtime/TileColliders.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::physics;
using game_production::Scene;

namespace {

constexpr float kStep = 1.f / 60.f;
const Vec3 kGravity{0, -9.81f, 0};

bool Near(float a, float b, float eps) { return std::fabs(a - b) < eps; }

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

// `at` にある 3D の箱 (`size`)。motion 無し: 剛体無し (動かない)。
int Box3(Scene& s, const char* name, Vec3 at, Vec3 size, std::optional<Motion> motion, float gravity = 1.f) {
    const int id = s.Create(name);
    Add<space3d::Transform>(s, id).position = at;
    Add<Collider>(s, id).size = size;
    if (motion) {
        Rigidbody& rb = Add<Rigidbody>(s, id);
        rb.motion = *motion;
        rb.gravityScale = gravity;
    }
    return id;
}

// 2D の箱。motion 無し: 剛体無し (動かない)。
int Box2(Scene& s, const char* name, Vec2 at, Vec2 size, std::optional<Motion> motion) {
    const int id = s.Create(name);
    Add<space2d::Transform2D>(s, id).position = at;
    Add<Collider2D>(s, id).size = size;
    if (motion) Add<Rigidbody>(s, id).motion = *motion;
    return id;
}

// 2D のキャラクター (足元を `feet` に)。
int Hero2(Scene& s, Vec2 feet) {
    const int id = s.Create("キャラクター");
    Add<space2d::Transform2D>(s, id).position = feet;
    Add<Character>(s, id);
    return id;
}

Vec3 At(Scene& s, int id) { return Get<space3d::Transform>(s, id).position; }
Vec2 At2(Scene& s, int id) { return Get<space2d::Transform2D>(s, id).position; }

void Run(PhysicsWorld& w, Scene& s, int steps, std::vector<game_production::HookCall>* hooks = nullptr) {
    for (int i = 0; i < steps; ++i) w.Step(s, kStep, kGravity, hooks, nullptr);
}

}  // namespace

// --- 決まり (純粋)。前のデータ (欄が無い) は上向き -------------------------------------------------------------------
RM_TEST(OneWay_RulesAndOldData) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(Near(OneWayUpOf(Vec3{0, 0, 0}).y, 1, 1e-6f) && Near(OneWayUpOf(Vec2{nan, 1}).y, 1, 1e-6f));
    CHECK(Near(OneWayUpOf(Vec2{-3, 0}).x, -1, 1e-6f));
    // 上向き・立ったカプセル: 一番低い所は足元 (前の「足元の高さ」と同じ)。横向き: 半径だけ。
    const ShapeDims d = DimsOf(Character{});
    const Vec3 center{2, 5 + d.offset.y, 0};
    CHECK(Near(CapsuleLowestAlong(center, {0, 1, 0}, d.halfHeight, d.radius, {0, 1, 0}), 5, 1e-4f));
    CHECK(Near(CapsuleLowestAlong(center, {0, 1, 0}, d.halfHeight, d.radius, {1, 0, 0}), 2 - d.radius, 1e-4f));
    CHECK(Near(CapsuleLowestAlong(center, {0, 1, 0}, d.halfHeight, d.radius, {0, -1, 0}), -(5 + 2 * d.offset.y), 1e-4f));  // (下向き: 頭)
    // キャラクター: 上向きなら「当たった所の高さ <= 足元 + 0.25」。
    const Vec3 up{0, 1, 0}, down{0, -3, 0};
    CHECK(OneWayCharacterAccepts(up, up, down, {2, 5.2f, 0}, 5) && !OneWayCharacterAccepts(up, up, down, {2, 5.3f, 0}, 5));
    CHECK(!OneWayCharacterAccepts(up, {0, -1, 0}, down, {2, 5, 0}, 5));      // (下から当たった)
    CHECK(!OneWayCharacterAccepts(up, up, {0, 3, 0}, {2, 5, 0}, 5));         // (上へ動いている)
    // 剛体: 向き・速さ (相手 - 形)・めり込み。
    CHECK(OneWayBodyAccepts(up, up, down, 0.01f));
    CHECK(!OneWayBodyAccepts(up, {0, -1, 0}, {0, 3, 0}, 0.01f) && !OneWayBodyAccepts(up, up, {0, 3, 0}, 0.01f) && !OneWayBodyAccepts(up, up, down, 0.5f));
    CHECK(OneWayBodyAccepts(up, up, {0, 0, 0}, 0.01f));  // (一緒に上へ動く台の上: 相対の速さは 0)
    // 前のデータ。
    Collider c;
    reflect::Load(c, *json::Parse(R"({"trigger": false})"));
    Collider2D c2;
    reflect::Load(c2, *json::Parse(R"({"trigger": false})"));
    CHECK(!c.oneWay && Near(c.oneWayUp.y, 1, 1e-6f) && !c2.oneWay && Near(c2.oneWayUp.y, 1, 1e-6f) && Near(StaticGeometry{}.oneWayUp.y, 1, 1e-6f));
}

// --- 上向きのコライダー (3D): 上から落ちた物は乗り、下から上へ飛ばした物は抜けて上に乗る --------------------------------
RM_TEST(OneWay_BodyLandsOnUpwardColliderAndPassesFromBelow) {
    Scene s = NewScene();
    const int floor = Box3(s, "床", {0, 0, 0}, {6, 0.2f, 4}, std::nullopt);
    Get<Collider>(s, floor).oneWay = true;
    const int above = Box3(s, "上の箱", {-1.5f, 3, 0}, {1, 1, 1}, Motion::Dynamic);
    const int below = Box3(s, "下の箱", {1.5f, -3, 0}, {1, 1, 1}, Motion::Dynamic);
    PhysicsWorld w;
    Run(w, s, 1);
    w.SetVelocity(s, below, {0, 12, 0});
    float top = -10;
    for (int i = 0; i < 60; ++i) {
        Run(w, s, 1);
        top = std::max(top, At(s, below).y);
    }
    CHECK(top > 2.f);  // (抜けた)
    Run(w, s, 180);
    CHECK(Near(At(s, above).y, 0.6f, 0.1f) && Near(At(s, below).y, 0.6f, 0.1f));
}

// --- 横向きの壁 (受け止める側 +X)。持ち主を回しても同じ (上向きのコライダーを Z まわりに -90 度) --------------------------
namespace {

// 壁 (x = 0 の近く) のある `s` で: +X の側から -X へ動く物は止まり、-X の側から +X へ動く物は抜ける。
void CheckSidewaysWall(Scene& s) {
    const int stopped = Box3(s, "止まる", {3, 0, 1}, {1, 1, 1}, Motion::Dynamic, 0.f);
    const int passes = Box3(s, "抜ける", {-3, 0, -1}, {1, 1, 1}, Motion::Dynamic, 0.f);
    PhysicsWorld w;
    Run(w, s, 1);
    w.SetVelocity(s, stopped, {-6, 0, 0});
    w.SetVelocity(s, passes, {6, 0, 0});
    Run(w, s, 90);
    CHECK(At(s, stopped).x > 0.4f && At(s, stopped).x < 1.f);
    CHECK(At(s, passes).x > 3.f);
}

}  // namespace

RM_TEST(OneWay_SidewaysWallAndRotatedOwner) {
    Scene s = NewScene();
    const int wall = Box3(s, "壁", {0, 0, 0}, {0.2f, 4, 4}, std::nullopt);
    Get<Collider>(s, wall).oneWay = true;
    Get<Collider>(s, wall).oneWayUp = {3, 0, 0};  // (長さは何でもよい)
    CheckSidewaysWall(s);
    // 寝かせた床 (受け止める側は上のまま) を Z まわりに -90 度: 受け止める側は +X。
    Scene r = NewScene();
    const int turned = Box3(r, "回した床", {0, 0, 0}, {4, 0.2f, 4}, std::nullopt);
    Get<Collider>(r, turned).oneWay = true;
    Get<space3d::Transform>(r, turned).rotation = {0, 0, -90};
    const Vec3 up = OneWayUpWorld(JointFrameOf(space3d::WorldMatrix(space3d::Mat4{}, Get<space3d::Transform>(r, turned))), Get<Collider>(r, turned).oneWayUp);
    CHECK(Near(up.x, 1, 1e-4f) && Near(up.y, 0, 1e-4f));
    CheckSidewaysWall(r);
}

// --- コライダー (2D) の上向きの台 ---------------------------------------------------------------------------------
RM_TEST(OneWay_Collider2DPlatform) {
    Scene s = NewScene();
    const int floor = Box2(s, "床", {0, 0}, {6, 0.2f}, std::nullopt);
    Get<Collider2D>(s, floor).oneWay = true;
    const int above = Box2(s, "上の箱", {-1.5f, 3}, {1, 1}, Motion::Dynamic);
    const int below = Box2(s, "下の箱", {1.5f, -3}, {1, 1}, Motion::Dynamic);
    PhysicsWorld w;
    Run(w, s, 1);
    w.SetVelocity(s, below, {0, 12, 0});
    float top = -10;
    for (int i = 0; i < 60; ++i) {
        Run(w, s, 1);
        top = std::max(top, At2(s, below).y);
    }
    CHECK(top > 2.f);
    Run(w, s, 180);
    CHECK(Near(At2(s, above).y, 0.6f, 0.1f) && Near(At2(s, below).y, 0.6f, 0.1f));
    // 向きを下にすると、上から落ちた物は抜ける。
    Scene f = NewScene();
    const int flipped = Box2(f, "下向きの床", {0, 0}, {6, 0.2f}, std::nullopt);
    Get<Collider2D>(f, flipped).oneWay = true;
    Get<Collider2D>(f, flipped).oneWayUp = {0, -1};
    const int box = Box2(f, "箱", {0, 3}, {1, 1}, Motion::Dynamic);
    PhysicsWorld wf;
    Run(wf, f, 90);
    CHECK(At2(f, box).y < -1.f);
}

// --- 上へ動くすり抜けの台 (キネマティック) に乗った物は、そのまま運ばれる (速さは台との差で見る) ------------------------------
RM_TEST(OneWay_RisingKinematicPlatformCarries) {
    Scene s = NewScene();
    const int lift = Box2(s, "台", {0, 0}, {4, 0.2f}, Motion::Kinematic);
    Get<Collider2D>(s, lift).oneWay = true;
    const int box = Box2(s, "箱", {0, 0.6f}, {1, 1}, Motion::Dynamic);
    PhysicsWorld w;
    Run(w, s, 30);
    CHECK(Near(At2(s, box).y, 0.6f, 0.1f));
    for (int i = 0; i < 60; ++i) {  // (2 m/s で上へ 1 秒)
        Get<space2d::Transform2D>(s, lift).position.y += 2 * kStep;
        Run(w, s, 1);
    }
    CHECK(Near(At2(s, lift).y, 2, 1e-3f) && Near(At2(s, box).y, 2.6f, 0.15f));
}

// --- トリガーは片側の設定を無視する (下から入っても知らせる) ------------------------------------------------------------
RM_TEST(OneWay_TriggerIgnoresOneWay) {
    Scene s = NewScene();
    const int zone = Box2(s, "範囲", {0, 0}, {6, 0.2f}, std::nullopt);
    Get<Collider2D>(s, zone).oneWay = true;
    Get<Collider2D>(s, zone).trigger = true;
    const int box = Box2(s, "箱", {0, -3}, {1, 1}, Motion::Dynamic);
    PhysicsWorld w;
    std::vector<game_production::HookCall> hooks;
    Run(w, s, 1, &hooks);
    w.SetVelocity(s, box, {0, 12, 0});
    Run(w, s, 40, &hooks);
    CHECK(std::any_of(hooks.begin(), hooks.end(), [&](const game_production::HookCall& h) {
        return h.entity == box && h.other == zone && h.hook == RM_HOOK_TRIGGER_ENTER;
    }));
}

// --- 2D のキャラクター: 上向きの台に乗る・下から跳んで抜けて上に立つ・横向きの壁 -----------------------------------------
RM_TEST(OneWay_Character2DLandsJumpsThroughAndSidewaysWall) {
    Scene s = NewScene();
    Get<Collider2D>(s, Box2(s, "床", {0, 0}, {6, 0.2f}, std::nullopt)).oneWay = true;
    const int hero = Hero2(s, {0, 3});
    PhysicsWorld w;
    Run(w, s, 90);
    CHECK(w.Grounded(hero) && Near(At2(s, hero).y, 0.1f, 0.1f));
    // 下から。
    Scene b = NewScene();
    Get<Collider2D>(b, Box2(b, "床", {0, 0}, {6, 0.2f}, std::nullopt)).oneWay = true;
    const int jumper = Hero2(b, {0, -3});
    PhysicsWorld wb;
    Run(wb, b, 1);
    CHECK(wb.Launch(b, jumper, {0, 11, 0}));
    Run(wb, b, 180);
    CHECK(wb.Grounded(jumper) && Near(At2(b, jumper).y, 0.1f, 0.1f));
    // 横向きの壁 (受け止める側 +X) の右から左へ歩くと止まる・左から右へ歩くと抜ける。
    for (const float from : {3.f, -3.f}) {
        Scene x = NewScene();
        Box2(x, "地面", {0, -0.5f}, {20, 1}, std::nullopt);
        const int wall = Box2(x, "壁", {0, 2}, {0.2f, 4}, std::nullopt);
        Get<Collider2D>(x, wall).oneWay = true;
        Get<Collider2D>(x, wall).oneWayUp = {1, 0};
        const int walker = Hero2(x, {from, 0});
        PhysicsWorld wx;
        Run(wx, x, 20);
        CHECK(wx.Move(x, walker, {from > 0 ? -3.f : 3.f, 0, 0}));
        Run(wx, x, 90);
        const float at = At2(x, walker).x;
        if (from > 0) {
            CHECK(at > 0.3f && at < 0.6f);  // (壁の右の面 0.1 + 半径 0.3)
        } else {
            CHECK(at > 1.f);
        }
    }
}

// --- タイル: 上下反転したすり抜け床は下からだけ当たる。向きの違うマスは別の形 ------------------------------------------------
namespace {

struct TileScene {
    Scene scene;
    RuntimeRegistry registry;
    game_production::AssetAccess assets;
    std::string tileset;
    int layer = 0, box = 0;
};

// すり抜け床のタイル 1 種類 (絵の元 1・(0, 0)) を区画 (0, 0) の下の 1 行 (`cells` の通り) に塗った層と、`boxAt` の動く箱。
void MakeTiles(TileScene& w, const std::string& cells, Vec2 boxAt) {
    using namespace rm::game_x_tilemap;
    w.scene.SetComponentTypes({&reflect::TypeOf<space2d::Transform2D>(), &reflect::TypeOf<TileGrid>(), &reflect::TypeOf<TileLayer>(),
                               &reflect::TypeOf<Rigidbody>(), &reflect::TypeOf<Collider2D>()});
    tilemap::Tileset set;
    set.sources.push_back({});
    tilemap::TileInfo floor;
    floor.source = 1;
    floor.shape = tilemap::TileShape::Full;
    floor.oneWay = true;
    tilemap::SetTile(set, floor);
    w.tileset = tilemap::WriteTileset(set);
    w.assets.bytes = [&w](const AssetRef& ref) -> std::optional<std::string> {
        if (ref.guid == "tiles") return w.tileset;
        return std::nullopt;
    };
    const int grid = w.scene.Create("grid");
    w.scene.AddComponent(grid, reflect::TypeOf<space2d::Transform2D>());
    w.scene.AddComponent(grid, reflect::TypeOf<TileGrid>());
    w.layer = w.scene.Create("ground", grid);
    w.scene.AddComponent(w.layer, reflect::TypeOf<space2d::Transform2D>());
    w.scene.AddComponent(w.layer, reflect::TypeOf<TileLayer>());
    TileLayer& layer = Get<TileLayer>(w.scene, w.layer);
    layer.tileset.guid = "tiles";
    layer.chunks = {{0, 0, cells}};
    w.box = Box2(w.scene, "箱", boxAt, {1, 1}, Motion::Dynamic);
    tilemap_x_physics::RegisterRuntime(w.registry);
}

void RunTiles(PhysicsWorld& world, TileScene& w, int steps) {
    for (int i = 0; i < steps; ++i) world.Step(w.scene, kStep, kGravity, nullptr, &w.assets, &w.registry);
}

std::string Row(tilemap::TileValue v) { return std::to_string(v) + "*32,0*992"; }  // (y = 0 の行: 上の面は 1 m)

}  // namespace

RM_TEST(OneWay_FlippedTileIsSolidFromBelowOnly) {
    const tilemap::TileValue flipped = tilemap::MakeTile(1, 0, 0, tilemap::kFlipY);
    // 上から落ちた箱は抜ける。
    TileScene from;
    MakeTiles(from, Row(flipped), {5.5f, 4});
    PhysicsWorld wf;
    RunTiles(wf, from, 120);
    CHECK(wf.StaticPieces() == 1 && At2(from.scene, from.box).y < -1.f);
    // 下から飛ばした箱は下の面に当たって戻る。
    TileScene up;
    MakeTiles(up, Row(flipped), {5.5f, -2});
    PhysicsWorld wu;
    RunTiles(wu, up, 1);
    wu.SetVelocity(up.scene, up.box, {0, 12, 0});
    float top = -10;
    for (int i = 0; i < 40; ++i) {
        RunTiles(wu, up, 1);
        top = std::max(top, At2(up.scene, up.box).y);
    }
    CHECK(top < -0.4f && At2(up.scene, up.box).y < -1.f);
    // 向き (反転・回転) の違うマスは別の形に分かれ、それぞれの受け止める側を持つ。
    TileScene mixed;
    const std::string cells = std::to_string(tilemap::MakeTile(1, 0, 0)) + "*2," + std::to_string(flipped) + "*2," +
                              std::to_string(tilemap::MakeTile(1, 0, 0, tilemap::kFlipDiagonal)) + "*2,0*1018";
    MakeTiles(mixed, cells, {5.5f, 4});
    tilemap_x_physics::TileColliders colliders(false);
    const auto pieces = colliders.Pieces(mixed.scene, mixed.layer, Get<game_x_tilemap::TileLayer>(mixed.scene, mixed.layer), mixed.assets.bytes);
    CHECK(pieces.size() == 3);
    int upward = 0, downward = 0, sideways = 0;
    for (const StaticPiece& p : pieces) {
        CHECK(p.geometry && p.geometry->oneWay);
        if (!p.geometry) continue;
        const Vec2 u = p.geometry->oneWayUp;
        upward += Near(u.y, 1, 1e-5f) ? 1 : 0;
        downward += Near(u.y, -1, 1e-5f) ? 1 : 0;
        sideways += Near(std::fabs(u.x), 1, 1e-5f) ? 1 : 0;
    }
    CHECK(upward == 1 && downward == 1 && sideways == 1);
}

// --- 下に降りる (DropThrough): 乗っているキャラクターと箱が抜けて落ち、時間が過ぎると下の台にはまた乗る ----------------------
RM_TEST(OneWay_DropThroughCharacterAndBody) {
    Scene s = NewScene();
    Get<Collider2D>(s, Box2(s, "上の台", {0, 0}, {6, 0.2f}, std::nullopt)).oneWay = true;
    Get<Collider2D>(s, Box2(s, "下の台", {0, -4}, {6, 0.2f}, std::nullopt)).oneWay = true;
    const int hero = Hero2(s, {-1.5f, 0.5f});
    const int box = Box2(s, "箱", {1.5f, 0.8f}, {1, 1}, Motion::Dynamic);
    PhysicsWorld w;
    Run(w, s, 90);
    CHECK(w.Grounded(hero) && Near(At2(s, hero).y, 0.1f, 0.1f) && Near(At2(s, box).y, 0.6f, 0.1f));
    CHECK(w.DropThrough(s, hero) && w.DropThrough(s, box));
    CHECK(w.DroppingThrough(hero) && w.DroppingThrough(box));
    Run(w, s, 30);
    CHECK(!w.DroppingThrough(hero) && !w.DroppingThrough(box));  // (0.3 秒で終わる)
    CHECK(At2(s, hero).y < -0.5f && At2(s, box).y < -0.3f);
    Run(w, s, 120);
    CHECK(w.Grounded(hero) && Near(At2(s, hero).y, -3.9f, 0.1f) && Near(At2(s, box).y, -3.4f, 0.1f));
    // 体もキャラクターも無い物: false。
    const int nothing = s.Create("何も無い");
    Add<space2d::Transform2D>(s, nothing);
    CHECK(!w.DropThrough(s, nothing) && !w.DroppingThrough(nothing));
}

// --- スクリプトの API (版 4: rm::Physics::DropThrough)。版 3 を先頭に持つ ------------------------------------------------
RM_TEST(OneWay_ScriptApi) {
    RuntimeRegistry registry;
    registry.BeginPlugin(physics::kPluginId.Id());
    physics::RegisterRuntime(registry);
    registry.EndPlugin();
    const auto parts = game_production::ScriptApiParts(registry);
    const auto* v3 = static_cast<const RmPhysicsApi3*>(game_production::FindScriptApiPart(parts, RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION3));
    const auto* api = static_cast<const RmPhysicsApi4*>(game_production::FindScriptApiPart(parts, RM_PART_PHYSICS, RM_PART_PHYSICS_VERSION4));
    CHECK(v3 != nullptr && api != nullptr);
    if (!v3 || !api) return;
    CHECK(api->v3.jointBreak == v3->jointBreak && api->v3.v2.sphereCast == v3->v2.sphereCast && api->v3.v2.v1.addForce == v3->v2.v1.addForce);
    Scene s = NewScene();
    const int box = Box2(s, "箱", {0, 1}, {1, 1}, Motion::Dynamic);
    game_production::ScriptWorld sw;
    sw.scene = &s;
    CHECK(api->dropThrough(&sw, static_cast<uint64_t>(box)) == 1 && api->dropThrough(&sw, 12345) == 0 && api->dropThrough(&sw, 0) == 0);
    CHECK(WorldOf(s).DroppingThrough(box));
}
