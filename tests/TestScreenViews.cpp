// 画面分け・カメラの映す枠・映す絵のテスト (game_production/runtime/ScreenViews・RenderPicture、ゲーム UI の
// キャンバスの「プレイヤーの画面」)。docs/SPLIT_SCREEN.md。

#include "Test.h"

#include "rm_engine/game_production/runtime/RenderPicture.h"
#include "rm_engine/game_production/runtime/ScreenViews.h"
#include "rm_engine/game_ui/runtime/UiLayout.h"
#include "rm_engine/game_ui/runtime/UiService.h"

#include <cmath>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_production;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

}  // namespace

RM_TEST(SplitAreas_NoGapNoOverlap) {
    // 奇数の幅でも、となりの枠の始まりとこの枠の終わりが同じ (すき間も重なりもない)。
    const auto lr = SplitAreas(SplitLayout::LeftRight, {1281, 721}, false);
    CHECK(lr.size() == 2);
    CHECK(lr[0].x == 0 && lr[0].y == 0 && lr[0].h == 721);
    CHECK(lr[0].x + lr[0].w == lr[1].x);
    CHECK(lr[1].x + lr[1].w == 1281);
    const auto four = SplitAreas(SplitLayout::Four, {1280, 720}, false);
    CHECK(four.size() == 4);
    CHECK((four[3] == ViewArea{640, 360, 640, 360}));
    CHECK(SplitAreas(SplitLayout::Three, {1280, 720}, false).size() == 3);  // (右下は空き)
    CHECK(PlayerCount(SplitLayout::One) == 1 && PlayerCount(SplitLayout::Three) == 3);
}

RM_TEST(SplitAreas_DividerOnlyInside) {
    // 境目の線: 内側の辺だけを半分ずつ削る (外の縁はそのまま)。
    const auto tb = SplitAreas(SplitLayout::TopBottom, {1280, 720}, true);
    CHECK((tb[0] == ViewArea{0, 0, 1280, 359.5f}));
    CHECK((tb[1] == ViewArea{0, 360.5f, 1280, 359.5f}));
    // 分けない: 削らない。
    const auto one = SplitAreas(SplitLayout::One, {1280, 720}, true);
    CHECK(one.size() == 1 && (one[0] == ViewArea{0, 0, 1280, 720}));
    CHECK((PlayerAreas(nullptr, {800, 600})[0] == ViewArea{0, 0, 800, 600}));
}

RM_TEST(InsetArea_InsideParent) {
    CameraOutput o;
    o.inset = true;
    o.position = {0.5f, 0.5f};
    o.size = {0.25f, 0.25f};
    const ViewArea a = InsetArea(o, {100, 0, 400, 200});
    CHECK((a == ViewArea{300, 100, 100, 50}));
    // はみ出す分は親の中に切る。
    o.position = {0.9f, -0.5f};
    o.size = {0.5f, 1.f};
    const ViewArea b = InsetArea(o, {0, 0, 100, 100});
    CHECK(Near(b.x, 90) && Near(b.y, 0) && Near(b.w, 10) && Near(b.h, 50));
}

RM_TEST(Widened_HorPlus) {
    // 横長 (画面と同じかもっと横長): そのまま。
    CHECK(WidenedFov(60, 16.f / 9.f, 16.f / 9.f) == 60);
    CHECK(WidenedFov(60, 16.f / 9.f, 3.f) == 60);
    CHECK(WidenedFov(60, 0, 0.5f) == 60);
    // 左右に分けた縦長の枠: 横に見える角度が画面全体のときと同じ。
    const float wide = 16.f / 9.f, narrow = 8.f / 9.f;
    const float fov = WidenedFov(60, wide, narrow);
    constexpr float kRad = 3.14159265f / 180.f;
    const float horizontalFull = std::atan(std::tan(30 * kRad) * wide);
    const float horizontalNarrow = std::atan(std::tan(fov * 0.5f * kRad) * narrow);
    CHECK(fov > 60);
    CHECK(Near(horizontalFull, horizontalNarrow, 1e-4f));
    CHECK(WidenedFov(150, wide, 0.05f) <= 170);  // (170 度まで)
    CHECK(Near(WidenedHeight(5, wide, narrow), 10));
    CHECK(WidenedHeight(5, wide, wide) == 5);
}

RM_TEST(PlanViews_OrderAndFallbacks) {
    CameraOutput target;
    target.target.guid = "0123456789abcdef0123456789abcdef";
    CameraOutput insetHigh, insetLow, insetP2;
    insetHigh.inset = insetLow.inset = insetP2.inset = true;
    insetHigh.order = 5;
    insetLow.order = -1;
    insetP2.screen = InsetScreen::Player2;
    const std::vector<CameraAt> cams = {{10, nullptr}, {11, &insetHigh}, {12, &target}, {13, &insetLow}, {14, &insetP2}, {15, nullptr}};
    // 分けない: 映す絵 → 1P (ゲームのカメラ) → 重ねる枠 (順の小さい方が先)。2P の画面に重ねる枠は出ない。
    const auto one = PlanViews(nullptr, 10, cams, {1280, 720});
    CHECK(one.size() == 4);
    CHECK(one[0].camera == 12 && one[0].target == target.target.guid && one[0].player == -1);
    CHECK(one[1].camera == 10 && one[1].player == 0 && one[1].wideAspect == 0 && (one[1].area == ViewArea{0, 0, 1280, 720}));
    CHECK(one[2].camera == 13 && one[2].inset);
    CHECK(one[3].camera == 11 && one[3].inset);
    // 左右に分ける: 1P が空ならゲームのカメラ。2P はシーンに出ているカメラだけ (出ていない: 0)。
    SplitScreen split;
    split.layout = SplitLayout::LeftRight;
    split.camera2.id = 15;
    const auto two = PlanViews(&split, 10, cams, {1280, 720});
    CHECK(two.size() == 6);
    CHECK(two[1].camera == 10 && two[1].player == 0 && Near(two[1].wideAspect, 1280.f / 720.f));
    CHECK(two[2].camera == 15 && two[2].player == 1);
    CHECK(two[3].camera == 13 && two[4].camera == 14 && two[5].camera == 11);  // (重ねる順: -1, 0, 5)
    CHECK(two[4].area.x >= 640);  // (2P の画面の中)
    split.camera2.id = 99;  // (シーンに無い)
    split.widen = false;
    const auto missing = PlanViews(&split, 10, cams, {1280, 720});
    CHECK(missing[2].camera == 0 && missing[2].wideAspect == 0);
}

RM_TEST(RenderPicture_ReadWrite) {
    RenderPicture p;
    p.width = 100000;  // (読むときに 4096 に切る)
    p.height = 1;
    std::string err;
    const auto back = ReadRenderPicture(WriteRenderPicture(p), &err);
    CHECK(back.has_value());
    CHECK(back && back->width == 4096 && back->height == 16);
    CHECK(!ReadRenderPicture(R"({"kind": "rm_engine.material", "width": 8})", &err));
    CHECK(!ReadRenderPicture("not json", &err));
    // 知らないキーは書き戻す。
    reflect::Unknowns u;
    const auto withExtra = ReadRenderPicture(R"({"kind": "rm_engine.render_picture", "width": 64, "height": 32, "later": 7})", &err, &u);
    CHECK(withExtra && withExtra->width == 64 && withExtra->height == 32);
    CHECK(WriteRenderPicture(*withExtra, &u).find("later") != std::string::npos);
    CHECK(IsRenderPictureFile("Minimap.RMRT") && IsRenderPictureFile("a.rmrt") && !IsRenderPictureFile("a.png") && !IsRenderPictureFile("rmrt"));
}

RM_TEST(GameUi_CanvasPlayerScreen) {
    using namespace rm::game_ui;
    UiScreen screen;
    screen.size = {1280, 720};
    UiCanvas canvas;
    canvas.safeArea = false;
    // 分けない: 全体と 1P は画面全体、2P は出ない。
    CHECK(CanvasArea(canvas, screen).has_value());
    canvas.player = InsetScreen::Player1;
    const auto p1 = CanvasArea(canvas, screen);
    CHECK(p1 && p1->w == 1280 && p1->h == 720);
    canvas.player = InsetScreen::Player2;
    CHECK(!CanvasArea(canvas, screen));
    // 左右に分けた: 2P は右の枠。セーフエリアを使うときはその中に切る。
    SplitScreen split;
    split.layout = SplitLayout::LeftRight;
    split.divider = false;
    game_production::GameSettings settings;
    settings.display.width = 1280;
    settings.display.height = 720;
    settings.display.safeAreaTopLeft = {0, 0};
    settings.display.safeAreaBottomRight = {40, 0};
    const UiScreen s2 = ScreenOf(settings, {1280, 720}, &split);
    CHECK(s2.players.size() == 2);
    const auto p2 = CanvasArea(canvas, s2);
    CHECK(p2 && p2->x == 640 && p2->w == 640);
    canvas.safeArea = true;
    const auto safe = CanvasArea(canvas, s2);
    CHECK(safe && safe->x == 640 && safe->w == 600);
    canvas.player = InsetScreen::Player3;
    CHECK(!CanvasArea(canvas, s2));
}
