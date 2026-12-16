// ペンとマウスのどちらを線の点にするか (src/ui/PenRouter。docs/PAINT.md 6 章): Windows が同じ動きを
// ペンとマウスの両方で送ってきても、点は 1 本 (線が 2 重にならない)・筆圧の無い点が混ざらない・
// ボタンはペンが触れた / 離れたときに 1 回ずつ。

#include "Test.h"

#include "ui/PenRouter.h"

using namespace rm::ui;

namespace {
PenPoint Touch(float x, float y, float pressure) {
    PenPoint p;
    p.x = x;
    p.y = y;
    p.contact = true;
    p.inkPressure = pressure;
    return p;
}
PenPoint Hover(float x, float y) {
    PenPoint p;
    p.x = x;
    p.y = y;
    return p;
}
}  // namespace

// 触れる -> 動く -> 離す: 左ボタンが 1 回押されて 1 回離れ、点は触れている間だけ (筆圧つき)。
RM_TEST(PenRouterStrokeMakesOnePressAndRelease) {
    PenRouter r;
    Input in;
    CHECK(r.Pen(in, 1000, Hover(10, 10), std::nullopt).button == -1);
    CHECK(in.pen.empty());
    CHECK(in.mouseX == 10 && in.mouseInside);
    const auto down = r.Pen(in, 1005, Touch(11, 10, 0.25f), std::nullopt);
    CHECK(down.button == 0 && down.down);
    CHECK(in.down[0] && in.pressed[0]);
    r.Pen(in, 1010, Touch(14, 12, 0.5f), std::nullopt);
    CHECK(r.Pen(in, 1015, Touch(18, 15, 0.75f), std::nullopt).button == -1);  // (押したまま: 変わらない)
    const auto up = r.Pen(in, 1020, Hover(19, 15), std::nullopt);
    CHECK(up.button == 0 && !up.down);
    CHECK(!in.down[0] && in.released[0]);
    CHECK(in.pen.size() == 3);
    CHECK(in.pen[0].pressure == 0.25f && in.pen[2].pressure == 0.75f);
    for (const PenSample& s : in.pen) CHECK(s.down && s.source == PenSource::Pen);
    CHECK(in.mouseX == 19 && in.mouseY == 15);
    CHECK(r.LastPressureFrom() == PressureFrom::WindowsInk);
}

// ペンと同じ動きのマウス (ドライバー・Windows が作ったもの) が間に来ても、点はペンの分だけ。
// 前はマウスの点 (筆圧 1・少し遅れた位置) が混ざり、線が 2 重になって筆圧が効かなかった。
RM_TEST(PenRouterIgnoresMouseWhilePenIsNear) {
    PenRouter r;
    Input in;
    r.Pen(in, 0, Touch(0, 0, 0.3f), std::nullopt);
    for (int i = 1; i <= 10; ++i) {
        r.Pen(in, static_cast<uint64_t>(i * 5), Touch(i * 3.f, 0, 0.3f), std::nullopt);
        CHECK(r.PenNear(static_cast<uint64_t>(i * 5)));
        in.mouseX = i * 3.f - 2;  // (遅れて届いたマウスの位置)
        r.MouseSample(in, static_cast<uint64_t>(i * 5), 0.9f);
    }
    CHECK(in.pen.size() == 11);
    for (const PenSample& s : in.pen) CHECK(s.pressure == 0.3f);
    // ペンを浮かせている間もマウスは使わない
    r.Pen(in, 60, Hover(40, 0), std::nullopt);
    CHECK(r.PenNear(60 + 1000));
    // 遠くへ離れて少したったら、マウスをまた使う
    r.PenGone(in, 100);
    CHECK(r.PenNear(100 + PenRouter::kQuietMs - 1));
    CHECK(!r.PenNear(100 + PenRouter::kQuietMs));
    const size_t before = in.pen.size();
    r.MouseSample(in, 100 + PenRouter::kQuietMs, std::nullopt);
    CHECK(in.pen.size() == before + 1);
    CHECK(in.pen.back().pressure == 1.f && in.pen.back().source == PenSource::Mouse);
}

// 浮かせたペンの知らせが長く来なければ (離れたことを取りこぼした)、マウスに戻る。触れている間は戻らない。
RM_TEST(PenRouterForgetsSilentHoveringPen) {
    PenRouter r;
    Input in;
    CHECK(!r.PenNear(0));  // (ペンが 1 度も来ていない: マウスだけの PC)
    r.Pen(in, 1000, Hover(1, 1), std::nullopt);
    CHECK(r.PenNear(1000 + PenRouter::kForgetMs - 1));
    CHECK(!r.PenNear(1000 + PenRouter::kForgetMs));
    r.Pen(in, 5000, Touch(1, 1, 1), std::nullopt);
    CHECK(r.PenNear(5000 + 60000));  // (押さえたまま動かさない)
}

// 筆圧の出どころはオプションどおり。ペンがマウスとして届く (Windows Ink がオフ) ときは WinTab の筆圧。
RM_TEST(PenRouterPressureFollowsApiChoice) {
    Input in;
    {
        PenRouter r;  // 自動: Windows Ink があればそれ
        r.Pen(in, 0, Touch(0, 0, 0.4f), 0.8f);
        CHECK(in.pen.back().pressure == 0.4f);
        PenPoint noInk = Touch(1, 0, 0);
        noInk.inkPressure.reset();
        r.Pen(in, 1, noInk, 0.8f);  // 無ければ WinTab
        CHECK(in.pen.back().pressure == 0.8f);
        CHECK(r.LastPressureFrom() == PressureFrom::WinTab);
        r.Pen(in, 2, noInk, std::nullopt);  // どちらも無い: 1
        CHECK(in.pen.back().pressure == 1.f && r.LastPressureFrom() == PressureFrom::None);
    }
    {
        PenRouter r;
        r.SetApi(PenApiChoice::WinTab);
        r.Pen(in, 0, Touch(0, 0, 0.4f), 0.8f);
        CHECK(in.pen.back().pressure == 0.8f);
        r.Pen(in, 1, Touch(1, 0, 0.4f), std::nullopt);  // WinTab が来ていない: Windows Ink のもの
        CHECK(in.pen.back().pressure == 0.4f);
    }
    {
        PenRouter r;
        r.SetApi(PenApiChoice::WindowsInk);
        r.Pen(in, 0, Touch(0, 0, 0.4f), 0.8f);
        CHECK(in.pen.back().pressure == 0.4f);
    }
    {
        PenRouter r;  // ペンの WM_POINTER が来ない PC: マウスの点に WinTab の筆圧
        Input m;
        m.mouseX = 5;
        m.Press(0);
        r.MouseSample(m, 0, 0.6f);
        CHECK(m.pen.size() == 1 && m.pen[0].pressure == 0.6f && m.pen[0].source == PenSource::Pen && m.pen[0].down);
        r.SetApi(PenApiChoice::WindowsInk);
        r.MouseSample(m, 0, 0.6f);
        CHECK(m.pen[1].pressure == 1.f && m.pen[1].source == PenSource::Mouse);
    }
}

// 横のボタンを押しながら触れる: 右ボタン (点は描かない)。消しゴムの側: 点に印。
RM_TEST(PenRouterBarrelAndEraser) {
    PenRouter r;
    Input in;
    PenPoint p = Touch(3, 3, 0.5f);
    p.barrel = true;
    const auto down = r.Pen(in, 0, p, std::nullopt);
    CHECK(down.button == 1 && in.down[1] && !in.down[0]);
    CHECK(!in.pen.empty() && !in.pen.back().down);
    r.Pen(in, 5, Hover(3, 3), std::nullopt);
    CHECK(!in.down[1] && in.released[1]);
    in.EndFrame();
    PenPoint e = Touch(4, 4, 0.5f);
    e.eraser = true;
    r.Pen(in, 10, e, std::nullopt);
    CHECK(in.down[0] && in.pen.size() == 1 && in.pen[0].eraser && in.pen[0].down);
    // ペンが取られた / 遠くへ: 押していたら離す
    const auto gone = r.PenGone(in, 20);
    CHECK(gone.button == 0 && !gone.down && !in.down[0] && !r.PenDown());
}
