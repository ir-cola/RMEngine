// 3D の世界の UI (plugins/rm_engine/game_ui_x_3d と game_ui の UiPlace) のテスト: 板の形 (向き・大きさ・下限と上限・
// 付く点・見える距離・カメラへ寄せる)、光線が板に当たる所、マウスの下の板 (隠れている物)、画面ではない場所に並べる木、
// マウスの点を板の点に直してボタンを押す。描く所 (WorldUiDraw: GPU) は画面で確かめる。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/game_ui/runtime/UiLayout.h"
#include "rm_engine/game_ui/runtime/UiPlace.h"
#include "rm_engine/game_ui/runtime/UiService.h"
#include "rm_engine/game_ui_x_3d/runtime/WorldUi.h"
#include "rm_engine/game_x_3d/runtime/Camera.h"
#include "rm_engine/space3d/runtime/Transform.h"
#include "rm_engine/space3d/runtime/View.h"

#include <cmath>
#include <vector>

using namespace rm;
using namespace rm::game_ui;
using namespace rm::game_ui_x_3d;
using game_production::Scene;
using space3d::Mat4;
using space3d::operator-;
using space3d::operator+;
using space3d::operator*;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::abs(a - b) < eps; }
bool NearV(Vec3 a, Vec3 b, float eps = 1e-3f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps); }
bool NearV(Vec2 a, Vec2 b, float eps = 1e-2f) { return Near(a.x, b.x, eps) && Near(a.y, b.y, eps); }

template <class T>
T* Add(Scene& s, int id) {
    s.AddComponent(id, reflect::TypeOf<T>());
    game_production::Component* c = s.Find(id)->FindComponent(reflect::TypeOf<T>().name);
    return c && c->Known() ? static_cast<T*>(c->value.Get()) : nullptr;
}

Mat4 Placed(Vec3 position, Vec3 rotation = {}) {
    space3d::Transform t;
    t.position = position;
    t.rotation = rotation;
    return space3d::LocalMatrix(t);
}

// カメラ: `eye` から `rotation` (0: +Z を見る)。16:9、画角 60 度。
struct Cam {
    Mat4 view, projection;
};
Cam CameraAt(Vec3 eye, Vec3 rotation = {}) {
    return {space3d::ViewFromWorld(Placed(eye, rotation)), space3d::Perspective(60.f, 16.f / 9.f, 0.1f, 1000.f)};
}

// 板の上の 2 点の、画面の縦 (NDC) の差。
float NdcHeight(const Cam& c, Vec3 top, Vec3 bottom) {
    const Mat4 vp = c.projection * c.view;
    return space3d::ProjectToNdc(vp, top)->y - space3d::ProjectToNdc(vp, bottom)->y;
}

}  // namespace

RM_TEST(WorldUi_Board_SizesOnScreen) {
    const Vec2 canvas{400, 100};
    const Cam near = CameraAt({0, 0, -10}), far = CameraAt({0, 0, -40});
    UiWorld w;
    w.pivot = {0.5f, 1};
    // 画面の上でいつも同じ: 高さ 1080 の画面で 1 単位 1 ドット = NDC で 100 x 2 / 1080 (距離によらない)。
    w.size = BoardSize::Screen;
    for (const Cam* c : {&near, &far}) {
        const auto b = PlaceBoard(w, Placed({}), canvas, c->view, c->projection);
        CHECK(b.has_value());
        if (b) CHECK(Near(NdcHeight(*c, b->corners[0], b->corners[3]), 200.f / 1080.f));
    }
    // 距離で小さくなる: 世界で 1 単位 0.005 m (2 m x 0.5 m)。付く点 (下の真ん中) が Transform の位置。
    w.size = BoardSize::World;
    const auto world = PlaceBoard(w, Placed({1, 2, 3}), canvas, near.view, near.projection);
    CHECK(world.has_value());
    if (world) {
        CHECK(Near(space3d::Length(world->corners[0] - world->corners[3]), 0.5f));
        CHECK(Near(space3d::Length(world->corners[1] - world->corners[0]), 2.f));
        CHECK(NearV((world->corners[2] + world->corners[3]) * 0.5f, {1, 2, 3}));
        CHECK(Near(world->alpha, 1) && Near(world->distance, space3d::Length(Vec3{1, 2, 13})));
    }
    // 下限と上限: 近い (1 m) と上限の 1.5 倍、遠い (40 m) と下限の 0.5 倍、その間 (5 m) は世界の大きさ。
    w.size = BoardSize::Clamped;
    auto clampedAt = [&](float distance) {
        const Cam c = CameraAt({0, 0, -distance});
        const auto b = PlaceBoard(w, Placed({}), canvas, c.view, c.projection);
        return b ? NdcHeight(c, b->corners[0], b->corners[3]) : -1.f;
    };
    CHECK(Near(clampedAt(1), 1.5f * 200.f / 1080.f));
    CHECK(Near(clampedAt(40), 0.5f * 200.f / 1080.f));
    {
        const Cam c = CameraAt({0, 0, -5});
        const auto b = PlaceBoard(w, Placed({}), canvas, c.view, c.projection);
        CHECK(b && Near(space3d::Length(b->corners[0] - b->corners[3]), 0.5f));
    }
    // 画面の上の大きさ 2 倍: 下限も 2 倍。
    w.screenScale = 2;
    CHECK(Near(clampedAt(40), 2.f * 0.5f * 200.f / 1080.f));
}

RM_TEST(WorldUi_Board_Facing) {
    const Vec2 canvas{400, 100};
    UiWorld w;
    w.size = BoardSize::World;
    // 上から斜めに見下ろすカメラ (X 軸で 45 度)。
    const Cam c = CameraAt({0, 10, -10}, {45, 0, 0});
    // カメラを向く: 板の右 = カメラの右、板の上 = カメラの上 (斜め)。
    w.facing = BoardFacing::Camera;
    auto b = PlaceBoard(w, Placed({}), canvas, c.view, c.projection);
    CHECK(b.has_value());
    if (b) {
        CHECK(NearV(space3d::Normalize(b->corners[1] - b->corners[0]), {1, 0, 0}));
        const Vec3 up = space3d::Normalize(b->corners[0] - b->corners[3]);
        CHECK(up.y > 0.6f && up.y < 0.8f && up.z > 0.6f);  // (上 = 奥へ傾いた)
    }
    // 縦に立ったまま: 上はまっすぐ上。
    w.facing = BoardFacing::Upright;
    b = PlaceBoard(w, Placed({}), canvas, c.view, c.projection);
    CHECK(b && NearV(space3d::Normalize(b->corners[0] - b->corners[3]), {0, 1, 0}) &&
          NearV(space3d::Normalize(b->corners[1] - b->corners[0]), {1, 0, 0}));
    // 横から見ても (カメラが Y 軸で 90 度): 立ったままカメラを向く。
    const Cam side = CameraAt({-10, 0, 0}, {0, 90, 0});
    b = PlaceBoard(w, Placed({}), canvas, side.view, side.projection);
    CHECK(b && NearV(space3d::Normalize(b->corners[0] - b->corners[3]), {0, 1, 0}) &&
          Near(std::abs(space3d::Normalize(b->corners[1] - b->corners[0]).z), 1));
    // 向きを固定: Transform の向き (Y 軸で 90 度: 右は X → -Z)。カメラが動いても同じ。
    w.facing = BoardFacing::Fixed;
    const Mat4 turned = Placed({}, {0, 90, 0});
    const Vec3 right = space3d::Normalize(space3d::TransformDirection(turned, {1, 0, 0}));
    b = PlaceBoard(w, turned, canvas, c.view, c.projection);
    const auto b2 = PlaceBoard(w, turned, canvas, side.view, side.projection);
    CHECK(b && b2 && NearV(space3d::Normalize(b->corners[1] - b->corners[0]), right) && NearV(b->corners[0], b2->corners[0]));
}

RM_TEST(WorldUi_Board_HiddenFadedAndPushed) {
    const Vec2 canvas{400, 100};
    const Cam c = CameraAt({0, 0, -10});
    UiWorld w;
    // カメラの後ろ: 出さない。大きさ 0 のキャンバスも。
    CHECK(!PlaceBoard(w, Placed({0, 0, -20}), canvas, c.view, c.projection));
    CHECK(!PlaceBoard(w, Placed({}), {0, 100}, c.view, c.projection));
    // 見える距離: 越えると消え、終わりの 1 割で薄くなる。
    w.maxDistance = 9;
    CHECK(!PlaceBoard(w, Placed({}), canvas, c.view, c.projection));
    w.maxDistance = 10.5f;
    auto b = PlaceBoard(w, Placed({}), canvas, c.view, c.projection);
    CHECK(b && Near(b->alpha, 0.5f / 1.05f));
    w.maxDistance = 100;
    b = PlaceBoard(w, Placed({}), canvas, c.view, c.projection);
    CHECK(b && Near(b->alpha, 1));
    // カメラへ寄せる: 板は 1 m 手前に、でも画面の上の大きさは同じ (どの大きさの決め方でも)。
    w.maxDistance = 0;
    for (BoardSize size : {BoardSize::Screen, BoardSize::World, BoardSize::Clamped}) {
        w.size = size;
        w.push = 0;
        const auto still = PlaceBoard(w, Placed({}), canvas, c.view, c.projection);
        w.push = 1;
        const auto pushed = PlaceBoard(w, Placed({}), canvas, c.view, c.projection);
        CHECK(still && pushed);
        if (still && pushed) {
            CHECK(Near(NdcHeight(c, still->corners[0], still->corners[3]), NdcHeight(c, pushed->corners[0], pushed->corners[3])));
            CHECK(Near(((pushed->corners[2] + pushed->corners[3]) * 0.5f).z, -1));
        }
    }
    // 寄せすぎてもカメラは越えない。
    w.push = 50;
    b = PlaceBoard(w, Placed({}), canvas, c.view, c.projection);
    CHECK(b && ((b->corners[2] + b->corners[3]) * 0.5f).z > -10);
}

RM_TEST(WorldUi_BoardPoint_WhereTheRayTouches) {
    const Vec2 canvas{400, 100};
    const Cam c = CameraAt({0, 0, -10});
    UiWorld w;
    w.size = BoardSize::World;
    w.pivot = {0.5f, 0.5f};
    const auto b = PlaceBoard(w, Placed({}), canvas, c.view, c.projection);
    CHECK(b.has_value());
    if (!b) return;
    // 真ん中を通る光線: 板の真ん中、距離 10。
    space3d::Ray ray{{0, 0, -10}, {0, 0, 1}};
    auto t = BoardPoint(*b, canvas, ray);
    CHECK(t && NearV(t->at, {200, 50}) && Near(t->distance, 10) && t->inside);
    // 右上の近く (+X、+Y): 板の点は右 (x 大) で上 (y 小)。
    ray.origin = {0.9f, 0.2f, -10};
    t = BoardPoint(*b, canvas, ray);
    CHECK(t && NearV(t->at, {380, 10}) && t->inside);
    // 板の外 (平面には当たる): 外と言う。
    ray.origin = {3, 0, -10};
    t = BoardPoint(*b, canvas, ray);
    CHECK(t && !t->inside && t->at.x > 400);
    // 後ろ向き・平行: 当たらない。
    CHECK(!BoardPoint(*b, canvas, space3d::Ray{{0, 0, -10}, {0, 0, -1}}));
    CHECK(!BoardPoint(*b, canvas, space3d::Ray{{0, 0, -10}, {1, 0, 0}}));
}

namespace {

Scene WorldScene() {
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<space3d::Transform>(), &reflect::TypeOf<game_x_3d::Camera>(), &reflect::TypeOf<UiCanvas>(),
                         &reflect::TypeOf<UiRect>(), &reflect::TypeOf<UiImage>(), &reflect::TypeOf<UiButton>(), &reflect::TypeOf<UiWorld>()},
                        {});
    return s;
}

int MakeButton(Scene& s, int parent, Vec2 size) {
    const int id = s.Create("ボタン", parent);
    Add<UiRect>(s, id)->size = size;
    Add<UiImage>(s, id);
    Add<UiButton>(s, id);
    return id;
}

}  // namespace

RM_TEST(WorldUi_BoardHits_UnderThePointer) {
    Scene s = WorldScene();
    const int cam = s.Create("カメラ");
    Add<space3d::Transform>(s, cam)->position = {0, 0, -10};
    Add<game_x_3d::Camera>(s, cam);
    const int canvas = s.Create("名札");
    Add<space3d::Transform>(s, canvas);
    Add<UiCanvas>(s, canvas)->reference = {400, 100};
    UiWorld* w = Add<UiWorld>(s, canvas);
    w->pivot = {0.5f, 0.5f};
    w->size = BoardSize::Screen;  // (1 単位 = 720 / 1080 ドット: 400 x 100 -> 267 x 67)
    CHECK(OwnsCanvas(*s.Find(canvas)) && !OwnsCanvas(*s.Find(cam)) && NearV(CanvasSize(*s.Find(canvas)), {400, 100}));
    SetPointerDepth({});
    // 画面の真ん中 = 板の真ん中。
    UiPlaceFrame f{s, static_cast<uint64_t>(cam), {1280, 720}, {640, 360}};
    std::vector<UiPlaceHit> hits;
    BoardHits(f, hits);
    CHECK(hits.size() == 1);
    if (hits.size() == 1) CHECK(hits[0].canvas == canvas && NearV(hits[0].at, {200, 50}) && hits[0].inside && !hits[0].hidden &&
                                  Near(hits[0].distance, 10, 0.2f));  // (光線は近い面から)
    // 次の絵に、マウスの所の深度を頼んだ。
    CHECK(AskedPointerDepth() && NearV(*AskedPointerDepth(), {0.5f, 0.5f}));
    // 板の右上の角の近く (右へ 120 ドット、上へ 30 ドット): 板の点は右上。
    f.pointer = {640 + 120, 360 - 30};
    hits.clear();
    BoardHits(f, hits);
    CHECK(hits.size() == 1 && hits[0].inside && hits[0].at.x > 370 && hits[0].at.y < 10);
    // 手前 (5 m) に物がある (読んだ深度): 隠れている。いつも一番手前なら隠れない。
    f.pointer = {640, 360};
    const Cam c = CameraAt({0, 0, -10});
    const Mat4 vp = c.projection * c.view;
    PointerDepth d;
    d.at = {0.5f, 0.5f};
    d.inverseViewProjection = *space3d::Inverse(vp);
    d.depth = space3d::ProjectToNdc(vp, {0, 0, -5})->z;
    d.valid = true;
    SetPointerDepth(d);
    CHECK(SceneDistance(d, space3d::Ray{{0, 0, -10}, {0, 0, 1}}, {0.5f, 0.5f}) && Near(*SceneDistance(d, space3d::Ray{{0, 0, -10}, {0, 0, 1}}, {0.5f, 0.5f}), 5, 1e-2f));
    hits.clear();
    BoardHits(f, hits);
    CHECK(hits.size() == 1 && hits[0].hidden);
    w->depth = BoardDepth::OnTop;
    hits.clear();
    BoardHits(f, hits);
    CHECK(hits.size() == 1 && !hits[0].hidden);
    // 後ろ (20 m) の物: 隠れない。マウスが動いた後の古い深度: 使わない。
    w->depth = BoardDepth::Hidden;
    d.depth = space3d::ProjectToNdc(vp, {0, 0, 10})->z;
    SetPointerDepth(d);
    hits.clear();
    BoardHits(f, hits);
    CHECK(hits.size() == 1 && !hits[0].hidden);
    CHECK(!SceneDistance(d, space3d::Ray{{0, 0, -10}, {0, 0, 1}}, {0.8f, 0.5f}));
    // カメラが無い: 何も無い。
    f.camera = static_cast<uint64_t>(canvas);
    hits.clear();
    BoardHits(f, hits);
    CHECK(hits.empty());
    SetPointerDepth({});
}

RM_TEST(WorldUi_Areas_ApartFromTheScreen) {
    for (int k : {1, 2, 64, 65, 200}) {
        const Vec2 o = PlacedOrigin(k);
        CHECK(AreaAt({o.x + 1, o.y + 1}) == k && AreaAt({o.x + 16000, o.y + 16000}) == k);
    }
    CHECK(AreaAt({10, 10}) == 0 && AreaAt({-10, 10}) == 0 && AreaAt({10, -10}) == 0);
}

namespace {

// 画面のキャンバス (真ん中にボタン) と 3D の世界のキャンバス (400 x 100 にボタン)。
struct TwoCanvases {
    Scene s = WorldScene();
    int screen = 0, screenButton = 0, world = 0, worldButton = 0;
    TwoCanvases() {
        screen = s.Create("画面");
        Add<UiCanvas>(s, screen)->reference = {1280, 720};
        screenButton = MakeButton(s, screen, {200, 100});
        world = s.Create("名札");
        Add<space3d::Transform>(s, world);
        Add<UiCanvas>(s, world)->reference = {400, 100};
        Add<UiWorld>(s, world);
        worldButton = MakeButton(s, world, {300, 60});
    }
};

UiElsewhere WorldCanvases() {
    UiElsewhere e;
    e.owns = [](const game_production::SceneEntity& c) { return OwnsCanvas(c); };
    return e;
}

}  // namespace

RM_TEST(WorldUi_Tree_PlacesWorldCanvasesElsewhere) {
    TwoCanvases t;
    const UiElsewhere e = WorldCanvases();
    const UiTree tree = BuildUi(t.s, {}, {}, &e);
    const UiNode* world = tree.Find(t.world);
    const UiNode* screen = tree.Find(t.screen);
    CHECK(world && screen && world->area == 1 && screen->area == 0);
    if (!world || !screen) return;
    // 箱は基準の解像度のまま (画面に合わせない)、場所は画面ではない所。子も同じ場所。
    CHECK(Near(world->box.w, 400) && Near(world->box.h, 100));
    CHECK(NearV(Apply(world->toScreen, {0, 0}), PlacedOrigin(1)));
    CHECK(tree.Find(t.worldButton) && tree.Find(t.worldButton)->area == 1);
    // マウス: 場所ごとに。キーとパッドで選ぶのは画面のキャンバスだけ。
    const Vec2 o = PlacedOrigin(1);
    CHECK(TopAt(tree, {640, 360}) == t.screenButton);
    CHECK(TopAt(tree, {o.x + 200, o.y + 50}) == t.worldButton);
    CHECK(TopAt(tree, {200, 50}) == 0);
    CHECK(NavigationCanvas(tree) == t.screen);
    // 置く側だけ (描く側の木): 画面のキャンバスは入らない。並べない (画面に描くとき): 3D の世界のキャンバスは入らない。
    UiElsewhere only = WorldCanvases();
    only.onlyElsewhere = true;
    const UiTree mine = BuildUi(t.s, {}, {}, &only);
    CHECK(mine.Find(t.world) && !mine.Find(t.screen));
    UiElsewhere hide = WorldCanvases();
    hide.place = [](const game_production::SceneEntity&, int) { return std::optional<Affine>(); };
    const UiTree shown = BuildUi(t.s, {}, {}, &hide);
    CHECK(!shown.Find(t.world) && !shown.Find(t.worldButton) && shown.Find(t.screen));
    // 置き方を渡す (描く側の絵の中の場所)。
    UiElsewhere atlas = WorldCanvases();
    atlas.place = [](const game_production::SceneEntity&, int) { return std::optional<Affine>(Translate({8, 8}) * Scaling(2, 2)); };
    const UiTree packed = BuildUi(t.s, {}, {}, &atlas);
    CHECK(packed.Find(t.world) && NearV(Apply(packed.Find(t.world)->toScreen, {400, 100}), {808, 208}));
    // 置くものが無い (つなぎを入れていない): 今までどおり画面に。
    const UiTree plain = BuildUi(t.s, {});
    CHECK(plain.Find(t.world) && plain.Find(t.world)->area == 0);
}

RM_TEST(WorldUi_Pointer_PressesTheButtonOnTheBoard) {
    TwoCanvases t;
    const UiElsewhere e = WorldCanvases();
    const UiTree tree = BuildUi(t.s, {}, {}, &e);
    const Vec2 o = PlacedOrigin(1);
    const Vec2 empty{100, 100};  // (画面の UI の何も無い所)
    UiPlaceHit hit{.canvas = t.world, .at = {200, 50}, .distance = 5, .inside = true};
    // 板の上: 板の点に直す。画面の UI が受ける所: そのまま (画面の UI がいつも手前)。
    CHECK(NearV(PointerInTree(tree, empty, std::span(&hit, 1)), {o.x + 200, o.y + 50}));
    CHECK(NearV(PointerInTree(tree, {640, 360}, std::span(&hit, 1)), {640, 360}));
    // 隠れている・板の外・板のボタンの無い所: 画面のまま。
    UiPlaceHit hidden = hit;
    hidden.hidden = true;
    CHECK(NearV(PointerInTree(tree, empty, std::span(&hidden, 1)), empty));
    UiPlaceHit outside = hit;
    outside.at = {500, 50};
    outside.inside = false;
    CHECK(NearV(PointerInTree(tree, empty, std::span(&outside, 1)), empty));
    UiPlaceHit edge = hit;
    edge.at = {10, 50};  // (ボタンは真ん中の 300 x 60)
    CHECK(NearV(PointerInTree(tree, empty, std::span(&edge, 1)), empty));
    // 押したまま板の外へ (スライダー): 板の点のまま。
    CHECK(NearV(PointerInTree(tree, empty, std::span(&outside, 1), t.world), {o.x + 500, o.y + 50}));
    // 近い板が先: 手前の板が受ける。
    TwoCanvases two;
    const int second = two.s.Create("名札 2");
    two.s.AddComponent(second, reflect::TypeOf<space3d::Transform>());
    Add<UiCanvas>(two.s, second)->reference = {400, 100};
    Add<UiWorld>(two.s, second);
    const int secondButton = MakeButton(two.s, second, {300, 60});
    const UiTree both = BuildUi(two.s, {}, {}, &e);
    const UiPlaceHit near{.canvas = second, .at = {200, 50}, .distance = 3, .inside = true};
    const UiPlaceHit far{.canvas = two.world, .at = {200, 50}, .distance = 8, .inside = true};
    const UiPlaceHit order[] = {near, far};
    CHECK(TopAt(both, PointerInTree(both, empty, order)) == secondButton);
    // ゲームのフレームを通して: 直した点でクリックすると、板のボタンが押される。
    UiFocus state;
    game_production::InputFrame none;
    const auto actions = game_production::DefaultInputActions();
    const Vec2 p = PointerInTree(tree, empty, std::span(&hit, 1));
    const UiStep step = StepUi(t.s, tree, p, false, true, true, actions, &none, &none, 0.016f, state);
    CHECK((step.clicked == std::vector<int>{t.worldButton}));
}

namespace {

bool OwnsAll(const game_production::SceneEntity& c) { return OwnsCanvas(c); }
void TwoHits(const UiPlaceFrame&, std::vector<UiPlaceHit>& out) {
    out.push_back({.canvas = 1, .distance = 9});
    out.push_back({.canvas = 2, .distance = 4});
}

}  // namespace

RM_TEST(WorldUi_Placers_FromTheRegistry) {
    TwoCanvases t;
    // つなぎが無い: 何も持たれない。
    RuntimeRegistry none;
    CHECK(!PlacedElsewhere(&none, *t.s.Find(t.world)) && !PlacedElsewhere(nullptr, *t.s.Find(t.world)));
    CHECK(!ElsewhereOf(&none).owns);
    // 置くプラグインがある: 3D の世界のキャンバスだけ持たれ、当たりは近い順。
    RuntimeRegistry r;
    static const UiPlaceInfo kPlace{&OwnsAll, &TwoHits};
    r.Contribute(kUiPlacePoint, kPlace);
    CHECK(PlacedElsewhere(&r, *t.s.Find(t.world)) && !PlacedElsewhere(&r, *t.s.Find(t.screen)));
    const auto hits = PlaceHits(&r, UiPlaceFrame{t.s});
    CHECK(hits.size() == 2 && hits[0].canvas == 2 && hits[1].canvas == 1);
    // UI タブ: 基準の解像度の形のまま、画面の真ん中に 9 割で (4 倍まで)。
    const UiElsewhere cards = CardsOf(&r, {1000, 1000});
    const UiTree tree = BuildUi(t.s, UiScreen{.size = {1000, 1000}}, {}, &cards);
    const UiNode* world = tree.Find(t.world);
    CHECK(world && Near(world->box.w, 400) && Near(world->box.h, 100));
    if (world) {
        CHECK(NearV(Apply(world->toScreen, {0, 0}), {50, 387.5f}));
        CHECK(NearV(Apply(world->toScreen, {400, 100}), {950, 612.5f}));
    }
}
