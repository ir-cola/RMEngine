// ドット絵 (docs/NEXT_DESIGN.md 8-b) のテスト: 純粋な計算 (PixelMath: 整数倍に置く・分けた画面のピクセル数・
// ピクセルの大きさをそろえる・格子にそろえる)、つなぎ ドット絵 × 2D の描き方 (PixelViewOf)、ゲーム制作 × 2D の
// 描く物を格子にそろえる (SnapDraws)、ゲームの設定にプラグインが足す欄 (GameSettingParts: 保存と読み込み・
// 知らない欄を残す・既定値・使うプラグイン)。

#include "Test.h"

#include "core/RuntimeRegistry.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_x_2d/runtime/Camera2D.h"
#include "rm_engine/game_x_2d/runtime/PixelView2D.h"
#include "rm_engine/game_x_2d/runtime/Sprite.h"
#include "rm_engine/pixel_art/runtime/PixelMath.h"
#include "rm_engine/pixel_art_x_2d/runtime/Id.h"
#include "rm_engine/pixel_art_x_2d/runtime/PixelScreen.h"
#include "rm_engine/pixel_art_x_2d/runtime/Register.h"

#include <cmath>

using namespace rm;
using namespace rm::pixel_art;
using game_production::GameSettings;

namespace {

bool Near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }
bool Same(const space2d::ScreenRect& a, const space2d::ScreenRect& b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.w, b.w) && Near(a.h, b.h); }

void Register(RuntimeRegistry& r, const PluginIdLiteral& id, void (*fn)(RuntimeRegistry&)) {
    r.BeginPlugin(id.Id());
    fn(r);
    r.EndPlugin();
}

game_x_2d::PixelView2DAsk Ask(float zoom, space2d::ScreenRect area, space2d::ScreenRect screen, Vec2 center = {0, 0}) {
    game_x_2d::PixelView2DAsk a;
    a.camera.center = center;
    a.camera.zoom = zoom;
    a.area = area;
    a.screen = screen;
    return a;
}

}  // namespace

RM_TEST(PixelArt_PlaceScaled_IntegerMultipleInTheMiddle) {
    // 1366 x 768 の窓に 320 x 180: 4 倍 (1280 x 720) を真ん中に。余りはふち。
    const Placement p = PlaceScaled(320, 180, {0, 0, 1366, 768}, 1.f, true);
    CHECK(p.scale == 4);
    CHECK(p.dest == (Area{43, 24, 1280, 720}));
    // ちょうど入る: ふちなし。
    CHECK(PlaceScaled(320, 180, {0, 0, 1280, 720}, 1.f, true).dest == (Area{0, 0, 1280, 720}));
    // 表示の拡大 150%: 本当のピクセルで整数倍 (1280 x 720 DIP = 1920 x 1080 ピクセル → 6 倍)。
    const Placement hi = PlaceScaled(320, 180, {0, 0, 1280, 720}, 1.5f, true);
    CHECK(hi.scale == 6);
    CHECK(Near(hi.dest.w * 1.5f, 1920) && Near(hi.dest.h * 1.5f, 1080));
    // 場所は area の中 (ずれた所に置いた画面)。
    const Placement at = PlaceScaled(100, 100, {10, 20, 250, 300}, 1.f, true);
    CHECK(at.scale == 2);
    CHECK(at.dest == (Area{35, 70, 200, 200}));
}

RM_TEST(PixelArt_PlaceScaled_SmallerAndFill) {
    // 小さな画面より狭い: 1/n に縮める (scale < 0)。
    const Placement shrunk = PlaceScaled(320, 180, {0, 0, 200, 150}, 1.f, true);
    CHECK(shrunk.scale == -2);
    CHECK(Near(shrunk.dest.w, 160) && Near(shrunk.dest.h, 90));
    // 画面いっぱい: 縦横の比は保ち、整数倍でなくてよい。
    const Placement fill = PlaceScaled(320, 180, {0, 0, 1000, 1000}, 1.f, false);
    CHECK(fill.scale == 0);
    CHECK(Near(fill.dest.w, 1000) && Near(fill.dest.h, 563) && Near(fill.dest.y, 219));
    // 大きさが無い: 置かない。
    CHECK(PlaceScaled(0, 180, {0, 0, 100, 100}, 1.f, true).dest.w == 0);
    CHECK(PlaceScaled(320, 180, {0, 0, 0, 100}, 1.f, true).dest.w == 0);
}

RM_TEST(PixelArt_PartPixels_UniformTexels_Snap) {
    CHECK(PartPixels(320, 640, 1280) == 160);  // (左右に分けた画面の 1 つ)
    CHECK(PartPixels(180, 720, 720) == 180);
    CHECK(PartPixels(320, 0, 0) == 320);        // (全体が分からない: 全部)
    CHECK(PartPixels(100000, 1, 1) == kMaxPixels);
    CHECK(UniformTexels(2.6f) == 3.f);
    CHECK(UniformTexels(1.2f) == 1.f);
    CHECK(Near(UniformTexels(0.45f), 0.5f));
    CHECK(Near(UniformTexels(0.3f), 1.f / 3.f));
    CHECK(UniformTexels(0) == 1.f);
    CHECK(UniformTexels(-1) == 1.f);
    // 偶数のピクセル数: 格子の上。奇数: 半分ずらす。
    CHECK(Near(SnapCenter(1.03f, 0.0625f, 320), 1.0f));
    CHECK(Near(SnapCenter(1.03f, 0.0625f, 321), 1.03125f));
    CHECK(Near(SnapCenter(1.03f, 0, 320), 1.03f));
    CHECK(Near(SnapOffset(0.26f, 0.25f), -0.01f));
    CHECK(Near(SnapOffset(-0.13f, 0.25f), -0.12f));
    CHECK(SnapOffset(0.3f, 0) == 0);
}

// 新しいスプライト・カメラの始めの値: オフなら変えない。オンならくっきり・同じ 1 単位のピクセル数・高さがちょうど映るカメラ。
RM_TEST(PixelArt_NewSpriteAndCamera) {
    using namespace rm::pixel_art_x_2d;
    PixelScreen off;
    game_x_2d::Sprite sprite;
    game_x_2d::Camera2D camera;
    NewSpriteFor(off, sprite);
    NewCameraFor(off, camera);
    CHECK(!sprite.crisp && sprite.pixelsPerUnit == 100.f && camera.size == 5.f);
    PixelScreen on;
    on.enabled = true;
    on.height = 180;
    on.pixelsPerUnit = 16;
    NewSpriteFor(on, sprite);
    NewCameraFor(on, camera);
    CHECK(sprite.crisp && sprite.pixelsPerUnit == 16.f);
    CHECK(Near(camera.size, 5.625f));
}

RM_TEST(PixelArt_PixelView_SameHeightUniformAndSnapped) {
    pixel_art_x_2d::PixelScreen s;
    // オフ: ふつうに描く。
    CHECK(!pixel_art_x_2d::PixelViewOf(s, Ask(72, {0, 0, 1280, 720}, {0, 0, 1280, 720})));
    s.enabled = true;
    // 見える大きさ 5 (縦 10 単位) を 720 DIP に: zoom 72。小さな画面 180 では 18 ピクセル / 単位 → 1 単位 16 ピクセルの
    // 絵の 1 ピクセルは 1.125 → そろえて 1 (zoom 16)。
    const auto v = pixel_art_x_2d::PixelViewOf(s, Ask(72, {0, 0, 1280, 720}, {0, 0, 1280, 720}, {0.51f, -0.2f}));
    CHECK(v.has_value());
    CHECK(v->width == 320 && v->height == 180);
    CHECK(Near(v->camera.zoom, 16));
    CHECK(Near(v->snap, 1.f / 16));
    CHECK(Near(v->camera.center.x, 0.5f) && Near(v->camera.center.y, -0.1875f));
    CHECK(Same(v->dest, {0, 0, 1280, 720}));
    // そろえない・合わせない: 高さだけ同じ。
    s.uniformPixels = false;
    s.snap = false;
    const auto raw = pixel_art_x_2d::PixelViewOf(s, Ask(72, {0, 0, 1280, 720}, {0, 0, 1280, 720}, {0.51f, -0.2f}));
    CHECK(raw && Near(raw->camera.zoom, 18) && raw->snap == 0 && Near(raw->camera.center.x, 0.51f));
    // 分けた画面の左半分: 小さな画面も半分の幅。
    const auto half = pixel_art_x_2d::PixelViewOf(s, Ask(72, {0, 0, 640, 720}, {0, 0, 1280, 720}));
    CHECK(half && half->width == 160 && half->height == 180);
    CHECK(Same(half->dest, {0, 0, 640, 720}));
}

RM_TEST(PixelArt_SnapDraws_MovesCornersOntoTheGrid) {
    space2d::SpriteDraw sprite;
    sprite.size = {1.0f, 0.5f};  // (角は中心から (-0.5, -0.25))
    sprite.world = space2d::Translation({0.3f, 0.1f});
    space2d::SpriteDraw batch;
    batch.batch = reinterpret_cast<ID2D1SpriteBatch*>(1);  // (中は見ない: 角は物の原点)
    batch.world = space2d::Translation({0.13f, -0.26f});
    space2d::SpriteDraw draws[] = {sprite, batch};
    game_x_2d::SnapDraws(draws, 0.25f);
    const Vec2 corner = space2d::TransformPoint(draws[0].world, {-0.5f, -0.25f});
    CHECK(Near(corner.x, -0.25f) && Near(corner.y, -0.25f));
    CHECK(Near(draws[1].world.tx, 0.25f) && Near(draws[1].world.ty, -0.25f));
    // 0: 何もしない。
    space2d::SpriteDraw same = sprite;
    game_x_2d::SnapDraws(std::span(&same, 1), 0);
    CHECK(same.world.tx == sprite.world.tx);
}

RM_TEST(PixelArt_GameSettingParts_SaveLoadAndKeepUnknown) {
    RuntimeRegistry registry;
    Register(registry, pixel_art_x_2d::kPluginId, &pixel_art_x_2d::RegisterRuntime);
    const auto types = game_production::GameSettingTypes(registry);
    CHECK(types.size() == 1);

    GameSettings a;
    a.parts.SetTypes(types);
    CHECK(a.parts.AllDefault());
    CHECK(a.parts.Get<pixel_art_x_2d::PixelScreen>() != nullptr);
    std::vector<PluginId> used;
    game_production::PluginsWithChangedGameSettings(a.parts, registry.Contributions<game_production::GameSettingInfo>(game_production::kGameSettingPoint), used);
    CHECK(used.empty());  // (既定のまま: そのプラグインに縛らない)
    a.parts.Get<pixel_art_x_2d::PixelScreen>()->enabled = true;
    a.parts.Get<pixel_art_x_2d::PixelScreen>()->width = 256;
    CHECK(!a.parts.AllDefault());
    game_production::PluginsWithChangedGameSettings(a.parts, registry.Contributions<game_production::GameSettingInfo>(game_production::kGameSettingPoint), used);
    CHECK(used.size() == 1 && used[0] == pixel_art_x_2d::kPluginId.Id());

    // 保存: "parts" に。知らない欄 (無いプラグインの物) も足しておく。
    json::Value saved = game_production::SaveGameSettings(a, nullptr);
    CHECK(saved.Get("parts").IsArray());
    json::Value other = json::Value::MakeObject();
    other.Set("type", "rm::someone::Unknown");
    json::Value data = json::Value::MakeObject();
    data.Set("x", 3);
    other.Set("data", data);
    json::Value parts = saved.Get("parts");
    parts.Push(other);
    saved.Set("parts", parts);

    GameSettings b;
    b.parts.SetTypes(types);
    reflect::Unknowns unknowns;
    game_production::LoadGameSettings(b, saved, &unknowns);
    CHECK(unknowns.keys.empty());  // ("parts" を知らないキーとして二重に持たない)
    const auto* s = b.parts.Get<pixel_art_x_2d::PixelScreen>();
    CHECK(s && s->enabled && s->width == 256 && s->height == 180);
    CHECK(b.parts.All().size() == 2 && !b.parts.Find("rm::someone::Unknown")->Known());
    // 書き戻すと知らない欄もそのまま。
    const json::Value again = game_production::SaveGameSettings(b, &unknowns);
    CHECK(again.Get("parts").Items().size() == 2);
    CHECK(again.Get("parts").Items()[1].Get("data").Get("x").AsInt(0) == 3);

    // 型を渡していない (プラグインが無い) ゲーム: 読んだまま持ち、後で型が来たら分かる。
    GameSettings c;
    game_production::LoadGameSettings(c, saved);
    CHECK(c.parts.Get<pixel_art_x_2d::PixelScreen>() == nullptr);
    c.parts.SetTypes(types);
    CHECK(c.parts.Get<pixel_art_x_2d::PixelScreen>() && c.parts.Get<pixel_art_x_2d::PixelScreen>()->width == 256);
    // "parts" の無い前の形: 既定値。
    GameSettings d;
    d.parts.SetTypes(types);
    game_production::LoadGameSettings(d, json::Value::MakeObject());
    CHECK(d.parts.AllDefault() && d.parts.All().size() == 1);
    CHECK(game_production::SaveGameSettings(GameSettings{}, nullptr).Find("parts") == nullptr);
}
