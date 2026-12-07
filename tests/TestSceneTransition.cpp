// シーンの切り替えの演出 (docs/SCENE_TRANSITION.md) のテスト: 進み方 (幕は真ん中・のぞくは写した次のフレームで切り替える、
// 実時間、行き過ぎる曲線でも 0..1)、形 (ワイプの帯・アイリスの穴・スライド・モザイク・絵で切る・画面割れの破片)、
// 頼む 1 か所 (二重の頼みは捨てて 1 回知らせる・既定と指定・スクリプトの表 版 2)、切り替える 1 か所 (SwitchAskedScene)、
// 演出の間は UI のボタンを押せない、■ で全部捨てる。

#include "Test.h"

#include "core/reflect/Data.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/Transition.h"
#include "rm_engine/game_production/runtime/TransitionShapes.h"
#include "rm_engine/game_production/runtime/sdk/RmAbi.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/game_ui/runtime/UiService.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace rm;
using namespace rm::game_production;

namespace {

bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }

SceneTransition Make(TransitionKind kind, float seconds, TransitionEase ease = TransitionEase::Linear) {
    SceneTransition t;
    t.kind = kind;
    t.seconds = seconds;
    t.ease = ease;
    return t;
}

// 演出を 1 フレーム進め、切り替える時なら切り替えたことにする (ホストがするように)。true: 今切り替えた。
bool Frame(TransitionRun& run, float dt) {
    if (!StepTransition(run, dt)) return false;
    TransitionSwitched(run);
    return true;
}

}  // namespace

// 幕 (フェード): 頼んだフレームの秒は数えず、前半で閉じ、真ん中をまたいだフレームは真ん中に引き戻して切り替える。
// 切り替えたフレーム (読む時間) も数えず、後半で開いて終わる。
RM_TEST(SceneTransition_CurtainSwitchesAtMiddle) {
    TransitionRun run;
    BeginTransition(run, Make(TransitionKind::Fade, 1), 7);
    CHECK(run.Active() && run.phase == TransitionPhase::Run && run.serial == 1 && run.seed == 7);
    CHECK(!Frame(run, 0.3f) && Near(run.elapsed, 0));  // (頼んだフレーム: 数えない)
    CHECK(!Frame(run, 0.3f) && Near(run.elapsed, 0.3f));
    TransitionLook look = LookOf(run);
    CHECK(look.visible && look.closing && !look.snapshot && !look.capture && Near(look.cover, 0.6f));
    CHECK(Frame(run, 0.3f) && Near(run.elapsed, 0.5f) && run.switched);  // 真ん中に引き戻して切り替える
    look = LookOf(run);
    CHECK(!look.closing && Near(look.cover, 1));  // (切り替えたフレームは閉じきったまま)
    CHECK(!Frame(run, 5) && Near(run.elapsed, 0.5f));  // (読む時間で飛ばない)
    CHECK(!Frame(run, 0.25f) && Near(LookOf(run).cover, 0.5f));
    CHECK(!Frame(run, 0.3f) && !run.Active() && !LookOf(run).visible);  // 終わり: 切り替えは 1 回だけ
    CHECK(!StepTransition(run, 1));
}

// のぞく (クロスフェード): 頼んだフレームに写し (capture)、次のフレームの初めに切り替え、写したものを消していく。
RM_TEST(SceneTransition_RevealSwitchesAfterCapture) {
    TransitionRun run;
    BeginTransition(run, Make(TransitionKind::CrossFade, 1), 1);
    CHECK(run.phase == TransitionPhase::Capture && LookOf(run).capture && !LookOf(run).snapshot);
    CHECK(!Frame(run, 0.2f) && LookOf(run).capture);  // 頼んだフレーム: この後に描くとき写す
    CHECK(Frame(run, 0.2f) && run.phase == TransitionPhase::Run && run.switched);  // 次のフレームの初め: 切り替える
    TransitionLook look = LookOf(run);
    CHECK(look.snapshot && !look.capture && Near(look.amount, 0));
    CHECK(!Frame(run, 0.5f) && Near(LookOf(run).amount, 0));  // (シーンを読んだフレーム: 数えない)
    CHECK(!Frame(run, 0.5f) && Near(LookOf(run).amount, 0.5f));
    CHECK(!Frame(run, 0.6f) && !run.Active());
}

// どれが初めに切り替えるか (ワイプとアイリスは見え方しだい)。カットと 0 秒は演出なし。
RM_TEST(SceneTransition_KindsAndEffect) {
    CHECK(!SwitchesAtStart(Make(TransitionKind::Fade, 1)) && !SwitchesAtStart(Make(TransitionKind::Mosaic, 1)));
    CHECK(SwitchesAtStart(Make(TransitionKind::CrossFade, 1)) && SwitchesAtStart(Make(TransitionKind::Slide, 1)) &&
          SwitchesAtStart(Make(TransitionKind::Crack, 1)) && SwitchesAtStart(Make(TransitionKind::RuleImage, 1)));
    SceneTransition wipe = Make(TransitionKind::Wipe, 1), iris = Make(TransitionKind::Iris, 1);
    CHECK(!SwitchesAtStart(wipe) && !SwitchesAtStart(iris));
    wipe.style = iris.style = TransitionStyle::Reveal;
    CHECK(SwitchesAtStart(wipe) && SwitchesAtStart(iris));
    CHECK(!HasEffect(Make(TransitionKind::Cut, 1)) && !HasEffect(Make(TransitionKind::Fade, 0)) && HasEffect(Make(TransitionKind::Fade, 0.1f)));
    CHECK(!HasEffect(CutTransition()));
    TransitionRun run;
    BeginTransition(run, Make(TransitionKind::Cut, 1), 1);
    CHECK(!run.Active() && run.serial == 1 && !StepTransition(run, 1));
    CHECK(std::string(TransitionName(TransitionKind::Fade)) == "フェード");
}

// 行き過ぎる曲線 (Back) やはねる曲線でも、幕の濃さと進み具合は 0..1 (前の画面が裏返らず、幕が透けない)。
RM_TEST(SceneTransition_OvershootingCurvesClamp) {
    for (const TransitionKind kind : {TransitionKind::Fade, TransitionKind::CrossFade}) {
        for (const TransitionEase ease : {TransitionEase::Back, TransitionEase::Bounce, TransitionEase::InOut}) {
            TransitionRun run;
            BeginTransition(run, Make(kind, 1, ease), 3);
            for (int i = 0; i < 80 && run.Active(); ++i) {
                Frame(run, 1.f / 60);
                const TransitionLook look = LookOf(run);
                CHECK(look.cover >= 0 && look.cover <= 1 && look.amount >= 0 && look.amount <= 1);
            }
        }
    }
    // Back は 0.9 で 1 を越える: 収めて 1。
    CHECK(Eased(EaseCurve::Back, 0.9f) > 1);
    TransitionRun run;
    BeginTransition(run, Make(TransitionKind::CrossFade, 1, TransitionEase::Back), 3);
    Frame(run, 0);
    Frame(run, 0);  // 切り替えた
    Frame(run, 0);  // (数えない)
    Frame(run, 0.9f);
    CHECK(Near(LookOf(run).amount, 1));
}

// 数は欄の範囲に収める (スクリプトが渡した値も同じ関数を通る)。
RM_TEST(SceneTransition_SanitizedClampsFields) {
    SceneTransition t = Make(TransitionKind::Mosaic, 100);
    t.cell = 1000;
    t.softness = -1;
    t.shardSize = 9;
    t.color = Color{2, -1, 0.5f, 3};
    const SceneTransition s = Sanitized(t);
    CHECK(s.kind == TransitionKind::Mosaic && Near(s.seconds, 30) && Near(s.cell, 256) && Near(s.softness, 0) && Near(s.shardSize, 0.5f));
    CHECK(Near(s.color.r, 1) && Near(s.color.g, 0) && Near(s.color.b, 0.5f) && Near(s.color.a, 1));
    // 保存して読み直すと同じ (データの定義は 1 か所: RM_STRUCT)。
    SceneTransition back;
    reflect::Load(back, reflect::Save(s));
    CHECK(reflect::Save(back) == reflect::Save(s));
}

// ワイプ: 帯は画面の中だけ。どの角度でも [0, a] と [a, 1] で画面をちょうど覆い、a が増えるほど広がる (途切れない)。
// 幕の前半の終わり (0..1) と後半の初め (0..1) は同じ形。
RM_TEST(SceneTransition_WipeBandIsContinuous) {
    const float w = 1280, h = 720, all = w * h;
    CHECK(Near(PolygonArea(WipeBand(w, h, 0, 0, 0.5f)), all * 0.5f, 4));
    CHECK(Near(PolygonArea(WipeBand(w, h, 90, 0, 0.25f)), all * 0.25f, 4));
    for (const float angle : {0.f, 30.f, 90.f, 135.f, 200.f, -45.f}) {
        CHECK(Near(PolygonArea(WipeBand(w, h, angle, 0, 1)), all, 4));
        float before = -1;
        for (int i = 0; i <= 20; ++i) {
            const float a = i / 20.f;
            const float lo = PolygonArea(WipeBand(w, h, angle, 0, a)), hi = PolygonArea(WipeBand(w, h, angle, a, 1));
            CHECK(Near(lo + hi, all, 8));
            CHECK(lo >= before - 0.5f);
            before = lo;
            for (const Vec2 p : WipeBand(w, h, angle, 0, a)) CHECK(p.x >= -0.01f && p.x <= w + 0.01f && p.y >= -0.01f && p.y <= h + 0.01f);
        }
    }
    CHECK(PolygonArea(WipeBand(w, h, 0, 0.5f, 0.5f)) < 1);
}

// アイリス: 1 で画面全部が見え (隠す所 0)、0 で全部隠れる。小さくなるほど隠す (丸も星も)。
RM_TEST(SceneTransition_IrisCoversMonotonic) {
    const float w = 1280, h = 720;
    for (const IrisShape shape : {IrisShape::Circle, IrisShape::Star}) {
        CHECK(Near(IrisCover(w, h, shape, 1), 0, 1e-3f));
        CHECK(Near(IrisCover(w, h, shape, 0), 1, 1e-3f));
        float before = 1.0001f;
        for (int i = 0; i <= 20; ++i) {
            const float c = IrisCover(w, h, shape, i / 20.f);
            CHECK(c >= 0 && c <= 1 && c <= before + 1e-4f);
            before = c;
        }
        CHECK(IrisHole(w, h, shape, 0.5f).size() >= 10);
    }
}

// スライド: 前の画面は向きへ出ていき、次のシーンはそのすぐ後ろ (画面 1 枚ぶん) から入る。モザイク・絵で切る。
RM_TEST(SceneTransition_SlideMosaicAndRule) {
    const float w = 1280, h = 720;
    CHECK(Near(SlideOldOffset(SlideDirection::Left, w, h, 0).x, 0) && Near(SlideOldOffset(SlideDirection::Left, w, h, 1).x, -w));
    for (const SlideDirection d : {SlideDirection::Left, SlideDirection::Right, SlideDirection::Up, SlideDirection::Down}) {
        for (const float a : {0.f, 0.3f, 1.f}) {
            const Vec2 o = SlideOldOffset(d, w, h, a), n = SlideNextOffset(d, w, h, a);
            CHECK(Near(std::fabs(n.x - o.x) + std::fabs(n.y - o.y), d == SlideDirection::Left || d == SlideDirection::Right ? w : h));
        }
        const Vec2 end = SlideNextOffset(d, w, h, 1);
        CHECK(Near(end.x, 0) && Near(end.y, 0));  // 終わり: 次のシーンがちょうど画面に
    }
    CHECK(Near(SlideOldOffset(SlideDirection::Down, w, h, 0.5f).y, h * 0.5f) && Near(SlideNextOffset(SlideDirection::Down, w, h, 0.5f).y, -h * 0.5f));
    CHECK(Near(MosaicCell(40, 0), 1) && Near(MosaicCell(40, 1), 40) && Near(MosaicCell(40, 0.5f), 20.5f));
    // 絵で切る: 0 で全部前の画面、1 で全部次のシーン、途中は暗い所から先に次のシーン。
    const RuleCut start = RuleThreshold(0, 0.1f), mid = RuleThreshold(0.5f, 0.1f), end = RuleThreshold(1, 0.1f);
    CHECK(Near(RuleAlpha(start, 0), 1) && Near(RuleAlpha(start, 1), 1));
    CHECK(Near(RuleAlpha(end, 0), 0) && Near(RuleAlpha(end, 1), 0));
    CHECK(Near(RuleAlpha(mid, 0.1f), 0) && Near(RuleAlpha(mid, 0.9f), 1));
    const RuleCut sharp = RuleThreshold(0.5f, 0);  // (ぼかし 0: くっきり、割らない)
    CHECK(std::isfinite(sharp.scale) && std::isfinite(sharp.offset) && RuleAlpha(sharp, 0.4f) == 0 && RuleAlpha(sharp, 0.6f) == 1);
}

// 画面割れ: 256 個まで、画面の中だけ、隙間も重なりもなく画面をちょうど覆う。同じ数からは同じ割れ方、違う数なら違う。
// 終わり (t = 1) ではどれも画面の下へ出ている。
RM_TEST(SceneTransition_CrackShardsWithinLimits) {
    const float w = 1280, h = 720;
    for (const float size : {0.03f, 0.08f, 0.15f, 0.5f}) {
        for (const uint32_t seed : {1u, 2u, 12345u, 0xFFFFFFFFu}) {
            const std::vector<Shard> shards = CrackShards(w, h, size, seed);
            CHECK(shards.size() >= 6 && shards.size() <= static_cast<size_t>(kMaxShards));
            float area = 0;
            for (const Shard& s : shards) {
                area += PolygonArea(s.points);
                CHECK(s.points.size() >= 3 && s.delay >= 0 && s.delay <= 0.35f);
                for (const Vec2 p : s.points) CHECK(p.x >= -0.01f && p.x <= w + 0.01f && p.y >= -0.01f && p.y <= h + 0.01f);
                const ShardPose still = PoseOf(s, 0, h);
                CHECK(Near(still.offset.x, 0) && Near(still.offset.y, 0) && Near(still.angle, 0));
                for (const Vec2 p : PosedPoints(s, PoseOf(s, 1, h))) CHECK(p.y > h);
            }
            CHECK(Near(area, w * h, w * h * 0.005f));
        }
    }
    const auto same = [](const std::vector<Shard>& a, const std::vector<Shard>& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i].points.size() != b[i].points.size()) return false;
            for (size_t j = 0; j < a[i].points.size(); ++j) {
                if (!(a[i].points[j] == b[i].points[j])) return false;
            }
        }
        return true;
    };
    CHECK(same(CrackShards(w, h, 0.15f, 9), CrackShards(w, h, 0.15f, 9)));
    CHECK(!same(CrackShards(w, h, 0.15f, 9), CrackShards(w, h, 0.15f, 10)));
    CHECK(CrackShards(0, h, 0.15f, 1).empty());
}

// 頼む 1 か所: 演出の間の頼みは捨てて (コンソールに 1 回)、切り替えは SwitchAskedScene の 1 回だけ。演出は実時間
// (world.unscaledDt) で進み、ゲームの時間の速さ 0 でも止まらない。終われば次の頼みを受ける。
RM_TEST(SceneTransition_SingleSwitchDropsSecondAsk) {
    ScriptWorld w;
    int warned = 0;
    w.log = [&](int level, std::string_view) { warned += level == 1 ? 1 : 0; };
    w.sceneNames = {"Title", "Stage", "End"};
    w.sceneIndex = 0;
    w.timeScale = 0;  // (止めたゲーム: 演出は実時間で進む)
    const RmApi api = MakeScriptApi(w);
    const auto* game2 = static_cast<const RmGameApi2*>(api.part(api.ctx, RM_PART_GAME, RM_PART_GAME_VERSION2));
    CHECK(game2 && game2->transitioning(api.ctx) == 0);
    const SceneTransition fade = Make(TransitionKind::Fade, 1);
    CHECK(AskScene(w, 1, &fade) && w.sceneAsked == 1 && w.transition.Active() && SceneBusy(w));
    CHECK(game2->transitioning(api.ctx) == 1);
    // 二重に頼む: 捨てる (知らせるのは 1 回)。スクリプトの表の頼みも同じ。
    CHECK(!AskScene(w, 2, nullptr) && warned == 1 && w.sceneAsked == 1);
    CHECK(api.core->loadScene(api.ctx, "End") == 0 && game2->loadScene(api.ctx, "End", nullptr) == 0 && warned == 1 && w.sceneAsked == 1);

    Scene playing;
    playing.Create("タイトル");
    ScriptModule m;
    ScriptRunner r;
    const std::vector<ScriptOrderEntry> order;
    std::vector<size_t> loaded;
    int before = 0;
    auto load = [&](size_t index, Scene& into, std::string*) {
        loaded.push_back(index);
        into.Create("ステージ");
        return true;
    };
    std::string err;
    auto step = [&](float dt) {
        w.unscaledDt = dt;
        return SwitchAskedScene(playing, w, r, m, order, load, &err, [&] { ++before; });
    };
    CHECK(step(0.3f) == SceneSwitch::None);  // (頼んだフレーム: 数えない)
    CHECK(step(0.3f) == SceneSwitch::None && loaded.empty());
    CHECK(step(0.3f) == SceneSwitch::Switched && loaded == std::vector<size_t>{1} && before == 1);  // 真ん中
    CHECK(w.sceneIndex == 1 && w.sceneAsked == -1 && w.scene == &playing && playing.Entities().size() == 1);
    CHECK(SceneBusy(w) && game2->transitioning(api.ctx) == 1);  // (後半: まだ演出の途中)
    CHECK(!AskScene(w, 2, nullptr) && warned == 1);           // (同じ演出の中: もう知らせない)
    for (int i = 0; i < 10; ++i) CHECK(step(0.1f) == SceneSwitch::None);
    CHECK(loaded.size() == 1 && !w.transition.Active() && !SceneBusy(w) && game2->transitioning(api.ctx) == 0);
    // 終わった: 次の頼みを受ける。
    CHECK(game2->loadSceneAt(api.ctx, 2, nullptr) == 1 && w.sceneAsked == 2);
    CHECK(step(0.016f) == SceneSwitch::Switched && w.sceneIndex == 2);  // (既定なし = カット: すぐ)
}

// 演出の指定: 頼みの演出 > ゲームの既定 > カット。スクリプトの表 (版 2) の数は収め、分からない種類は既定に。
RM_TEST(SceneTransition_DefaultVersusExplicit) {
    ScriptWorld w;
    std::string warned;
    w.log = [&](int level, std::string_view t) {
        if (level == 1) warned += t;
    };
    w.sceneNames = {"Title", "Stage"};
    SceneTransition def = Make(TransitionKind::Wipe, 2);
    def.angle = 90;
    // 既定なし: カット (演出なし。頼みはすぐ切り替わる)。
    CHECK(AskScene(w, 1, nullptr) && !w.transition.Active() && w.sceneAsked == 1);
    w.sceneAsked = -1;
    w.defaultTransition = &def;
    CHECK(AskScene(w, 1, nullptr) && w.transition.how.kind == TransitionKind::Wipe && Near(w.transition.how.seconds, 2) && Near(w.transition.how.angle, 90));
    ResetTransition(w.transition);
    w.sceneAsked = -1;
    const SceneTransition cross = Make(TransitionKind::CrossFade, 0.4f);
    CHECK(AskScene(w, 1, &cross) && w.transition.how.kind == TransitionKind::CrossFade && Near(w.transition.how.seconds, 0.4f));
    ResetTransition(w.transition);
    w.sceneAsked = -1;
    // 頼みのカットは既定より強い。
    const SceneTransition cut = CutTransition();
    CHECK(AskScene(w, 1, &cut) && !w.transition.Active());
    w.sceneAsked = -1;
    // スクリプトの表 版 2。
    const RmApi api = MakeScriptApi(w);
    const auto* game2 = static_cast<const RmGameApi2*>(api.part(api.ctx, RM_PART_GAME, RM_PART_GAME_VERSION2));
    CHECK(game2 != nullptr);
    RmTransition t{};
    t.size = sizeof(RmTransition);
    t.kind = RM_TRANSITION_RULE_IMAGE;
    t.seconds = 99;
    t.color[3] = 1;
    t.ease = 5;
    t.softness = 3;
    t.cell = 40;
    t.shardSize = 0.15f;
    std::memcpy(t.image, "0123456789abcdef0123456789abcdef", 33);
    CHECK(game2->loadScene(api.ctx, "Stage", &t) == 1);
    const SceneTransition& got = w.transition.how;
    CHECK(got.kind == TransitionKind::RuleImage && Near(got.seconds, 30) && Near(got.softness, 1) && got.ease == TransitionEase::Back &&
          got.image.guid == "0123456789abcdef0123456789abcdef");
    ResetTransition(w.transition);
    w.sceneAsked = -1;
    t.kind = 42;  // 分からない種類: 既定で (知らせる)
    CHECK(game2->loadSceneAt(api.ctx, 1, &t) == 1 && w.transition.how.kind == TransitionKind::Wipe && !warned.empty());
    ResetTransition(w.transition);
    w.sceneAsked = -1;
    t.kind = RM_TRANSITION_IRIS;
    t.reveal = 1;
    t.shape = 1;
    t.seconds = std::numeric_limits<float>::quiet_NaN();
    CHECK(game2->loadScene(api.ctx, "Stage", &t) == 1);
    CHECK(w.transition.how.kind == TransitionKind::Iris && w.transition.how.style == TransitionStyle::Reveal && w.transition.how.shape == IrisShape::Star &&
          std::isfinite(w.transition.how.seconds));
    // 核の表の loadScene (演出を知らない古いスクリプト) は既定。
    ResetTransition(w.transition);
    w.sceneAsked = -1;
    CHECK(api.core->loadScene(api.ctx, "Stage") == 1 && w.transition.how.kind == TransitionKind::Wipe);
}

// ■: 演出の途中も全部捨てる (次の Play に持ち越さない)。番号は続く (描く側の写した絵は使われない)。
RM_TEST(SceneTransition_StopResetsEverything) {
    TransitionRun run;
    BeginTransition(run, Make(TransitionKind::Crack, 1), 5);
    Frame(run, 0);
    Frame(run, 0);
    Frame(run, 0.3f);
    CHECK(run.Active() && run.switched && run.serial == 1);
    ResetTransition(run);
    CHECK(!run.Active() && !run.switched && run.elapsed == 0 && !run.told && run.serial == 1 && !LookOf(run).visible);
    BeginTransition(run, Make(TransitionKind::Fade, 1), 5);
    CHECK(run.serial == 2);
}

// 演出の間は UI のボタンを押せない (マウスもキーも届かない)。ボタンの「シーンを切り替える」は自分の演出か既定で頼む。
RM_TEST(SceneTransition_UiButtonsBlockedDuringTransition) {
    using namespace rm::game_ui;
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<UiCanvas>(), &reflect::TypeOf<UiRect>(), &reflect::TypeOf<UiImage>(), &reflect::TypeOf<UiButton>()}, {});
    const int canvas = s.Create("UI");
    s.AddComponent(canvas, reflect::TypeOf<UiCanvas>());
    static_cast<UiCanvas*>(s.Find(canvas)->FindComponent(reflect::TypeOf<UiCanvas>().name)->value.Get())->reference = {1280, 720};
    const int b = s.Create("ボタン", canvas);
    s.AddComponent(b, reflect::TypeOf<UiRect>());
    s.AddComponent(b, reflect::TypeOf<UiImage>());
    s.AddComponent(b, reflect::TypeOf<UiButton>());
    static_cast<UiRect*>(s.Find(b)->FindComponent(reflect::TypeOf<UiRect>().name)->value.Get())->size = {200, 100};
    auto* button = static_cast<UiButton*>(s.Find(b)->FindComponent(reflect::TypeOf<UiButton>().name)->value.Get());
    const AssetRef stage{"0123456789abcdef0123456789abcd11"};
    button->actions.push_back({});
    button->actions.back().kind = UiActionKind::LoadScene;
    button->actions.back().scene = stage;

    GameSettings settings;
    settings.transition = Make(TransitionKind::Fade, 1);
    PlayHost host;
    host.settings = &settings;
    UiService service(host);
    ScriptWorld world;
    world.scene = &s;
    world.sceneNames = {"Title", "Stage"};
    world.sceneIds = {"", stage.guid};
    world.defaultTransition = &settings.transition;
    int warned = 0;
    world.log = [&](int level, std::string_view) { warned += level == 1 ? 1 : 0; };
    auto click = [&] {
        std::vector<HookCall> asked;
        PlayFrame f{s, 0, 0.016f};
        f.screen = {1280, 720};
        f.pointer = Vec2{640, 360};
        f.pointerWentDown = f.pointerWentUp = true;
        f.world = &world;
        f.hooks = &asked;
        TextInputAsk ask;
        f.textInput = &ask;
        service.Frame(f);
        return asked.size();
    };
    CHECK(click() == 1 && world.sceneAsked == 1 && world.transition.Active() && world.transition.how.kind == TransitionKind::Fade);  // 既定
    CHECK(click() == 0 && warned == 0);  // 演出の間: 押せない (捨てる知らせもない - 押されていない)
    ResetTransition(world.transition);
    world.sceneAsked = 1;  // (頼んで、まだ切り替えていない: これも押せない)
    CHECK(click() == 0);
    world.sceneAsked = -1;
    // 自分の演出を指定したボタン。
    button->actions.back().ownTransition = true;
    button->actions.back().transition = Make(TransitionKind::Slide, 0.5f);
    CHECK(click() == 1 && world.transition.how.kind == TransitionKind::Slide && Near(world.transition.how.seconds, 0.5f));
}
