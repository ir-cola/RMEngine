// つなぎ ゲーム制作 × 形の加工 (plugins/rm_engine/game_x_mesh_edit) のテスト: Play の中でシーンの物を斬る (SliceScene.h)。
// 元の物が裏・コピーが表のかけらになる・かけらの真ん中が Transform の位置・子は位置の側へ (ワールドの位置は変えない)・
// 重さを体積で分ける・コライダーがメッシュになる・斬れる回数・スクリプトの表 (rm::Slice) とイベント "Sliced"・
// 回って鏡に映った物も閉じた形のまま・かけらが時間で消える・物理の当たりがかけらの形になる (止まった物・動く物)。

#include "Test.h"

#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_x_3d/runtime/MadeMeshes.h"
#include "rm_engine/game_x_3d/runtime/MeshRenderer.h"
#include "rm_engine/game_x_3d/runtime/ScriptTransform3D.h"
#include "rm_engine/game_x_mesh_edit/runtime/Register.h"
#include "rm_engine/game_x_mesh_edit/runtime/ScriptSlice.h"
#include "rm_engine/game_x_mesh_edit/runtime/SliceScene.h"
#include "rm_engine/game_x_mesh_edit/runtime/Sliceable.h"
#include "rm_engine/game_x_mesh_edit/runtime/sdk/RMSliceAbi.h"
#include "rm_engine/mesh_edit/runtime/Slice.h"
#include "rm_engine/physics/runtime/Components.h"
#include "rm_engine/physics/runtime/PhysicsWorld.h"
#include "rm_engine/space3d/runtime/Transform.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>

using namespace rm;
using namespace rm::game_x_mesh_edit;
using game_production::Scene;

namespace {

bool Near(float a, float b, float tol = 1e-3f) { return std::fabs(a - b) <= tol; }

Scene NewScene() {
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::MeshRenderer>(), &reflect::TypeOf<Sliceable>(),
                         &reflect::TypeOf<SliceBlade>(), &reflect::TypeOf<physics::Rigidbody>(), &reflect::TypeOf<physics::Collider>()});
    return s;
}

template <class T>
T* Find(Scene& s, int id) {
    game_production::SceneEntity* e = s.Find(id);
    game_production::Component* c = e ? e->FindComponent(reflect::TypeOf<T>().name) : nullptr;
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}
template <class T>
T& Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    return *Find<T>(s, id);
}

Vec3 WorldAt(const Scene& s, int id) { return space3d::TransformPoint(game_x_3d::WorldMatrixOf(s, id), {0, 0, 0}); }

// 箱の丸太: 位置 (2, 1, 0)・大きさ (2, 1, 1) (ワールドで x が 1..3)・重さ 10 kg。子 2 つ (ワールドの x 2.6 と 1.4)。
int Log(Scene& s, int* frontKid = nullptr, int* backKid = nullptr) {
    const int log = s.Create("丸太");
    auto& t = Add<space3d::Transform>(s, log);
    t.position = {2, 1, 0};
    t.scale = {2, 1, 1};
    Add<game_x_3d::MeshRenderer>(s, log).shape = game_x_3d::MeshShape::Box;
    Add<Sliceable>(s, log);
    Add<physics::Collider>(s, log);
    Add<physics::Rigidbody>(s, log).mass = 10;
    const int a = s.Create("表の印", log);
    Add<space3d::Transform>(s, a).position = {0.3f, 0, 0};
    const int b = s.Create("裏の印", log);
    Add<space3d::Transform>(s, b).position = {-0.3f, 0, 0};
    if (frontKid) *frontKid = a;
    if (backKid) *backKid = b;
    return log;
}

// x = `x` の所の、+X を表にする平らな刃。
WorldBlade PlaneX(float x) {
    WorldBlade b;
    b.blade.origin = {x, 1, 0};
    b.blade.across = {0, 1, 0};
    b.blade.normal = {1, 0, 0};
    return b;
}

const space3d::MeshData& MeshOf(Scene& s, int id) { return *game_x_3d::MadeMeshOf(s, Find<game_x_3d::MeshRenderer>(s, id)->made)->mesh; }

}  // namespace

RM_TEST(SliceScene_BoxSplitsIntoTwoEntities) {
    Scene s = NewScene();
    int frontKid = 0, backKid = 0;
    const int log = Log(s, &frontKid, &backKid);
    const SplitResult r = CutInPlay(s, nullptr, log, PlaneX(2.2f));
    CHECK(r.front != 0 && r.back == log && r.front != log);
    // かけらの真ん中が Transform の位置 (ワールド: 表は x 2.2..3、裏は 1..2.2)。
    CHECK(Near(Find<space3d::Transform>(s, r.front)->position.x, 2.6f));
    CHECK(Near(Find<space3d::Transform>(s, r.back)->position.x, 1.6f));
    // 形は物の空間 (大きさ 2 で割る): 表 0.4・裏 0.6。閉じている。
    CHECK(Near(mesh_edit::Volume(MeshOf(s, r.front)), 0.4f) && Near(mesh_edit::Volume(MeshOf(s, r.back)), 0.6f));
    CHECK(mesh_edit::Closed(MeshOf(s, r.front)) && mesh_edit::Closed(MeshOf(s, r.back)));
    CHECK(game_x_3d::FindMadeMeshes(s)->Count() == 2);
    // 重さは体積で・コライダーはメッシュに・斬った回数。
    CHECK(Near(Find<physics::Rigidbody>(s, r.front)->mass, 4) && Near(Find<physics::Rigidbody>(s, r.back)->mass, 6));
    CHECK(Find<physics::Collider>(s, r.front)->shape == physics::Shape::Mesh);
    CHECK(Find<Sliceable>(s, r.front)->cuts == 1 && Find<Sliceable>(s, r.back)->cuts == 1);
    // 子は位置の側へ。ワールドの位置は変わらない。
    CHECK(s.Find(frontKid)->data.parent == r.front && s.Find(backKid)->data.parent == r.back);
    CHECK(Near(WorldAt(s, frontKid).x, 2.6f) && Near(WorldAt(s, backKid).x, 1.4f));
    CHECK(s.Children(r.front).size() == 1 && s.Children(r.back).size() == 1);
}

RM_TEST(SliceScene_MissAndLimitsDoNotCut) {
    Scene s = NewScene();
    const int log = Log(s);
    CHECK(CutInPlay(s, nullptr, log, PlaneX(5)).front == 0);  // 外れた
    // 範囲 (線の向きの幅) の外。
    WorldBlade far = PlaneX(2.2f);
    far.blade.origin.y = 10;
    far.reach = 1;
    CHECK(CutInPlay(s, nullptr, log, far).front == 0);
    // 斬れる回数 1: かけらはもう斬れない。
    Find<Sliceable>(s, log)->maxCuts = 1;
    const SplitResult r = CutInPlay(s, nullptr, log, PlaneX(2.2f));
    CHECK(r.front != 0);
    CHECK(CutInPlay(s, nullptr, r.front, PlaneX(2.5f)).front == 0);
    // 部品「斬れる」が無い物は Play では斬らない。
    const int box = s.Create("箱");
    Add<space3d::Transform>(s, box);
    Add<game_x_3d::MeshRenderer>(s, box).shape = game_x_3d::MeshShape::Box;
    CHECK(CutInPlay(s, nullptr, box, PlaneX(0)).front == 0);
}

RM_TEST(SliceScene_TurnedAndMirroredStayClosed) {
    Scene s = NewScene();
    const int id = s.Create("鏡");
    auto& t = Add<space3d::Transform>(s, id);
    t.rotation = {0, 30, 10};
    t.scale = {-1, 1.5f, 1};
    Add<game_x_3d::MeshRenderer>(s, id).shape = game_x_3d::MeshShape::Sphere;
    Add<Sliceable>(s, id);
    WorldBlade b;
    b.blade.origin = {0.1f, 0.2f, 0};
    b.blade.across = {0, 0, 1};
    b.blade.normal = {1, 1, 0};
    b.blade.line = mesh_edit::BladeLine({.shape = mesh_edit::BladeShape::Wave, .length = 1, .height = 0.1f, .waves = 2, .segments = 8});
    const float whole = mesh_edit::Volume(space3d::ShapeMesh(space3d::Shape::Sphere));
    const SplitResult r = CutInPlay(s, nullptr, id, b);
    CHECK(r.front != 0);
    const float a = mesh_edit::Volume(MeshOf(s, r.front)), c = mesh_edit::Volume(MeshOf(s, r.back));
    CHECK(a > 0 && c > 0);  // 表が外を向いたまま (鏡に映しても)
    CHECK(Near(a + c, whole, 2e-3f));
    CHECK(mesh_edit::Closed(MeshOf(s, r.front)) && mesh_edit::Closed(MeshOf(s, r.back)));
    // 表のかけらの頂点は、ワールドで全部刃の表の側 (裏のかけらは裏)。
    auto sides = [&](int piece) {
        const space3d::MeshData& m = MeshOf(s, piece);
        const space3d::Mat4 world = game_x_3d::WorldMatrixOf(s, piece);
        float lo = 1e9f, hi = -1e9f;
        for (const space3d::MeshVertex& v : m.vertices) {
            const float side = mesh_edit::SideOf(b.blade, space3d::TransformPoint(world, v.position));
            lo = std::min(lo, side);
            hi = std::max(hi, side);
        }
        return std::pair{lo, hi};
    };
    const auto [frontLo, frontHi] = sides(r.front);
    const auto [backLo, backHi] = sides(r.back);
    CHECK(frontLo > -1e-3f && frontHi > 0.1f);
    CHECK(backHi < 1e-3f && backLo < -0.1f);
}

RM_TEST(SliceScene_ScriptTableAndEvents) {
    Scene s = NewScene();
    const int log = Log(s);
    game_production::ScriptWorld w;
    w.scene = &s;
    const auto* t = static_cast<const RmSliceApi*>(ScriptSlicePart().table);
    CHECK(t->cuts(&w, static_cast<uint64_t>(log)) == 0);
    RmSliceBlade raw{};
    raw.origin[0] = 2.2f, raw.origin[1] = 1;
    raw.across[1] = 1;
    raw.normal[0] = 1;
    raw.length = 1, raw.waves = 2, raw.segments = 12;
    uint64_t front = 0, back = 0;
    CHECK(t->cut(&w, static_cast<uint64_t>(log), &raw, &front, &back) == 1);
    CHECK(back == static_cast<uint64_t>(log) && front != 0);
    CHECK(t->cuts(&w, front) == 1);
    CHECK(w.events.size() == 2 && w.events[0].name == "Sliced" && w.events[0].target == static_cast<int>(front) &&
          w.events[0].entity == log);
    // 刃の部品で: 斬る物を決めた刃。
    const int bladeId = s.Create("刃");
    Add<space3d::Transform>(s, bladeId).position = {2.6f, 1, 0};
    Find<space3d::Transform>(s, bladeId)->rotation = {0, 0, -90};  // Y (表) が +X へ
    Add<SliceBlade>(s, bladeId).target.id = front;
    uint64_t pieces[4] = {};
    CHECK(t->cutWith(&w, static_cast<uint64_t>(bladeId), pieces, 4) == 1);
    CHECK(pieces[1] == front && pieces[0] != 0);
    CHECK(t->cutAll(&w, &raw, nullptr, 0) == 0);  // x = 2.2 は今は切り口: どのかけらも片側
    CHECK(t->cut(&w, 999999, &raw, &front, &back) == 0);
}

RM_TEST(SliceScene_SmallPiecesAndFadingPieces) {
    Scene s = NewScene();
    const int log = Log(s);
    Sliceable& sl = *Find<Sliceable>(s, log);
    sl.minVolume = 0.3f;  // 表 (ワールドで 0.1) は消える
    sl.keep = PieceKeep::Fade;
    sl.lifetime = 1;
    sl.fadeTime = 0.5f;
    game_production::ScriptWorld w;
    w.scene = &s;
    const SplitResult r = CutInPlay(s, &w, log, PlaneX(2.9f));
    CHECK(r.front != 0);
    CHECK(w.destroyAsked.size() == 1 && w.destroyAsked[0] == r.front);
    w.destroyAsked.clear();
    // 時間で消す: 1 秒たつと薄くなり始め、1.5 秒で消すと頼む。
    RuntimeRegistry registry;
    RegisterRuntime(registry);
    std::unique_ptr<game_production::PlayService> pieces;
    for (const auto& c : registry.Contributions<game_production::PlayServiceInfo>(game_production::kPlayServicePoint)) {
        if (std::string(c.item->name) == "rm_engine.game_x_mesh_edit.pieces") pieces = c.item->create({});
    }
    CHECK(pieces != nullptr);
    if (!pieces) return;
    game_production::PlayFrame f{s};
    f.dt = 0.6f;
    f.world = &w;
    pieces->Frame(f);
    CHECK(Find<game_x_3d::MeshRenderer>(s, r.back)->color.a == 1);
    pieces->Frame(f);  // 1.2 秒: 0.2 / 0.5 だけ薄く
    CHECK(Near(Find<game_x_3d::MeshRenderer>(s, r.back)->color.a, 0.6f));
    pieces->Frame(f);  // 1.8 秒
    CHECK(w.destroyAsked.size() == 2);  // (表は消すと頼んだまま Frame を回している: 両方)
}

// かけらの当たりはかけらの形: 止まった箱を斜めに斬って表のかけらを消すと、上からのレイは斬った面に当たる (元の箱の上ではない)。
// 動く物のかけら (凸包) は床の上で止まる (床を抜けない)。
RM_TEST(SliceScene_PiecesCollideWithTheirOwnShape) {
    Scene s = NewScene();
    const int floor = s.Create("床");
    auto& ft = Add<space3d::Transform>(s, floor);
    ft.position = {0, -0.5f, 0};
    ft.scale = {20, 1, 20};
    Add<physics::Collider>(s, floor);
    // 止まった箱: ワールドで x -1..1・y 0.5..1.5。
    const int box = s.Create("箱");
    auto& bt = Add<space3d::Transform>(s, box);
    bt.position = {0, 1, 0};
    bt.scale = {2, 1, 1};
    Add<game_x_3d::MeshRenderer>(s, box).shape = game_x_3d::MeshShape::Box;
    Sliceable& sl = Add<Sliceable>(s, box);
    sl.makeDynamic = false;
    sl.separate = 0;
    Add<physics::Collider>(s, box);
    physics::PhysicsWorld w;
    const Vec3 gravity{0, -9.81f, 0};
    w.Step(s, 1.f / 60.f, gravity, nullptr, nullptr);
    auto topAt = [&](float x) {
        const auto hit = w.Raycast({x, 10, 0}, {0, -1, 0}, 20);
        return hit ? 10 - hit->distance : -100.f;
    };
    CHECK(Near(topAt(0.25f), 1.5f, 0.02f));
    // 面 x + y = 1 で斬る (表は右上)。
    WorldBlade cut;
    cut.blade.origin = {0, 1, 0};
    cut.blade.across = {1, -1, 0};
    cut.blade.normal = {1, 1, 0};
    const SplitResult r = CutInPlay(s, nullptr, box, cut);
    CHECK(r.front != 0);
    if (r.front == 0) return;
    CHECK(Find<physics::Collider>(s, r.front)->shape == physics::Shape::Mesh && Find<physics::Collider>(s, r.back)->shape == physics::Shape::Mesh);
    const int gone[] = {r.front};
    s.Delete(gone);
    w.Step(s, 1.f / 60.f, gravity, nullptr, nullptr);
    CHECK(Near(topAt(0.25f), 0.75f, 0.02f));   // 裏のかけらの斬った面 (y = 1 - x)
    CHECK(Near(topAt(-0.5f), 1.5f, 0.02f));    // 斬っていない所は元の高さ
    CHECK(Near(topAt(0.75f), 0.0f, 0.02f));    // 表のかけらがあった所は、もう床まで何も無い

    // 動く物: 高い所の箱を縦に斬ると、2 つのかけらがそれぞれ床の上に落ちて止まる。
    const int high = s.Create("高い箱");
    auto& ht = Add<space3d::Transform>(s, high);
    ht.position = {6, 3, 0};
    Add<game_x_3d::MeshRenderer>(s, high).shape = game_x_3d::MeshShape::Box;
    Add<Sliceable>(s, high);
    Add<physics::Collider>(s, high);
    Add<physics::Rigidbody>(s, high).mass = 2;
    w.Step(s, 1.f / 60.f, gravity, nullptr, nullptr);
    WorldBlade down;
    down.blade.origin = {6, 3, 0};
    down.blade.across = {0, 1, 0};
    down.blade.normal = {1, 0, 0};
    const SplitResult d = CutInPlay(s, nullptr, high, down);
    CHECK(d.front != 0);
    if (d.front == 0) return;
    for (int i = 0; i < 240; ++i) w.Step(s, 1.f / 60.f, gravity, nullptr, nullptr);
    for (const int piece : {d.front, d.back}) {
        const Vec3 at = WorldAt(s, piece);
        CHECK(at.y > 0.1f && at.y < 1.0f);  // 床 (y 0) の上 (幅 0.5・高さ 1 のかけら)
    }
    CHECK(WorldAt(s, d.front).x > WorldAt(s, d.back).x);  // 表は +X 側
}
