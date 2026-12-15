// 起動のロゴ (game/SplashPlan.h) の純粋な部分: 時計 (フェード・待つ・飛ばす)、ロゴを置く所、書き出しの並び
// (game_production の SplashPlanOf / SplashLogoPath)、白か黒 (InkOn)。

#include "Test.h"

#include "base/Math.h"
#include "game/SplashPlan.h"
#include "rm_engine/game_production/editor/GameExport.h"

#include <cmath>

using namespace rm;

namespace {
bool Near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) <= e; }
}  // namespace

RM_TEST(Splash_FadeInHoldFadeOut) {
    game::SplashClock c({2.f}, 0.6f);
    CHECK(!c.Done() && c.Card() == 0 && Near(c.Alpha(), 0));
    c.Advance(0.3, true);
    CHECK(Near(c.Alpha(), 0.5f) && !c.FullyShown());
    c.Advance(0.3, true);
    CHECK(Near(c.Alpha(), 1) && c.FullyShown());
    c.Advance(0.6, true);  // 1.2 秒: まだ止まっている
    CHECK(Near(c.Alpha(), 1));
    c.Advance(0.25, true);
    c.Advance(0.25, true);  // 1.7 秒: 消えている途中
    CHECK(Near(c.Alpha(), 0.5f));
    c.Advance(0.4, true);
    CHECK(c.Done() && Near(c.Alpha(), 0));
}

RM_TEST(Splash_LongStepDoesNotSkipFadeOut) {
    // 読み込みで止まっていた (1 回の長い歩み): 消え始めは出しきった濃さから。
    game::SplashClock c({2.f}, 0.6f);
    c.Advance(0.6, true);
    c.Advance(5.0, true);
    CHECK(!c.Done() && Near(c.Alpha(), 1));
    c.Advance(0.3, true);
    CHECK(Near(c.Alpha(), 0.5f));
}

RM_TEST(Splash_WaitsForLoadOnLastCard) {
    game::SplashClock c({1.f, 1.f}, 0.2f);
    c.Advance(1.5, false);  // 1 枚目は読み込み中でも進む (長い歩みでも消えるところは飛ばさない)
    CHECK(c.Card() == 0);
    c.Advance(0.3, false);
    CHECK(c.Card() == 1);
    for (int i = 0; i < 50; ++i) c.Advance(0.1, false);  // 最後の 1 枚は読み終わるまで出したまま
    CHECK(c.Card() == 1 && Near(c.Alpha(), 1));
    CHECK(!c.Skip(false));  // 読み込み中の最後の 1 枚は飛ばせない
    c.Advance(0.1, true);
    c.Advance(0.2, true);
    CHECK(c.Done());
    // フェードが 0 でも待つ (出す時間ちょうどで次へ行かない)。
    game::SplashClock z({1.f}, 0.f);
    for (int i = 0; i < 30; ++i) z.Advance(0.1, false);
    CHECK(!z.Done() && Near(z.Alpha(), 1));
    z.Advance(0.1, true);
    CHECK(z.Done());
}

RM_TEST(Splash_SkipCurrentCardOnly) {
    game::SplashClock c({2.f, 2.f}, 0.6f);
    c.Advance(0.3, true);
    CHECK(!c.Skip(true));  // 出てから 0.5 秒までは飛ばせない
    c.Advance(0.5, true);
    CHECK(c.Skip(true) && !c.Skip(true));
    CHECK(Near(c.Alpha(), 1));
    c.Advance(game::kSplashSkipFade / 2, true);
    CHECK(Near(c.Alpha(), 0.5f) && c.Card() == 0);
    c.Advance(game::kSplashSkipFade, true);
    CHECK(c.Card() == 1 && Near(c.Alpha(), 0));  // 次の 1 枚は飛ばしていない
    game::SplashClock none({}, 0.6f);
    CHECK(none.Done());
}

RM_TEST(Splash_ShortCardHalvesFade) {
    game::SplashClock c({0.5f}, 0.6f);  // フェードは 0.25 秒ずつ
    c.Advance(0.25, true);
    CHECK(Near(c.Alpha(), 1) && c.FullyShown());
    c.Advance(0.125, true);
    CHECK(Near(c.Alpha(), 0.5f));
}

RM_TEST(Splash_LogoRect) {
    // 高さは画面の 1/4・真ん中。
    const ui::Rect r = game::SplashLogoRect({0, 0, 1280, 720}, 400, 100);
    CHECK(Near(r.h, 180) && Near(r.w, 720) && Near(r.x, 280) && Near(r.y, 270));
    // 横に長すぎる絵は幅が 8 割まで。
    const ui::Rect wide = game::SplashLogoRect({10, 20, 400, 400}, 1000, 100);
    CHECK(Near(wide.w, 320) && Near(wide.h, 32) && Near(wide.x, 50) && Near(wide.y, 204));
    CHECK(game::SplashLogoRect({0, 0, 100, 100}, 0, 10).w == 0);
}

RM_TEST(Splash_PlanFromSettings) {
    game_production::SplashSettings s;
    game::SplashPlan p = game_production::SplashPlanOf(s);  // 既定: エンジンのロゴを出す・黒・0.6 秒・飛ばせる
    CHECK(p.cards.size() == 1 && p.cards[0].image == game::kEngineLogoPath && p.cards[0].tint && Near(p.cards[0].seconds, 2));
    CHECK(p.background == (Color{0, 0, 0, 1}) && Near(p.fade, 0.6f) && p.skippable);
    s.engineLogo = false;
    CHECK(game_production::SplashPlanOf(s).cards.empty());
    CHECK(game_production::SplashLogoPath(0, ".PNG") == "rm/splash/1.png");
    // 1 色のロゴの色: 背景の上で目立つほう。
    CHECK(InkOn(Color{0, 0, 0, 1}) == (Color{1, 1, 1, 1}));
    CHECK(InkOn(Color{1, 1, 1, 1}) == (Color{0, 0, 0, 1}));
    CHECK(InkOn(Color{0.9f, 0.85f, 0.2f, 1}) == (Color{0, 0, 0, 1}));
}
