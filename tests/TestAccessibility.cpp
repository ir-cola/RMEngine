// アクセシビリティのテスト (docs/ACCESSIBILITY.md): 遊ぶ人の設定のファイル (game_production/runtime/PlayerOptions)・
// スクリプトの rm::Options (ScriptOptions)・効かせる値 (accessibility/runtime/Effective)・揺れの倍率 (CameraShake)・
// 動きを減らす (PlayerComfort)・文字の倍率と枠 (game_ui/runtime/UiLayout)・字幕の並びと音の向き (accessibility/runtime/Subtitles)。

#include "Test.h"

#include "base/Json.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/accessibility/runtime/Effective.h"
#include "rm_engine/accessibility/runtime/Id.h"
#include "rm_engine/accessibility/runtime/Register.h"
#include "rm_engine/accessibility/runtime/Subtitles.h"
#include "rm_engine/game_production/runtime/CameraShake.h"
#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/PlayerComfort.h"
#include "rm_engine/game_production/runtime/PlayerOptions.h"
#include "rm_engine/game_production/runtime/ScreenColor.h"
#include "rm_engine/game_production/runtime/ScriptScreen.h"
#include "rm_engine/game_production/runtime/ScriptOptions.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/sdk/RMOptionsAbi.h"
#include "rm_engine/game_production/runtime/sdk/RMScreenAbi.h"
#include "rm_engine/game_ui/runtime/UiComponents.h"
#include "rm_engine/game_ui/runtime/UiLayout.h"

#include <cmath>
#include <filesystem>
#include <string>

using namespace rm;
using namespace rm::game_production;

namespace {

const void* Defaults(const GameSettings& s) { return &s.accessibility.defaults; }
const PlayerOptionGroup kGroup{"accessibility", &reflect::TypeOf<AccessibilityOptions>, &Defaults};

json::Value Doc(const PlayerOptions& o) { return *json::Parse(o.Write()); }

}  // namespace

RM_TEST(PlayerOptions_WritesOnlyWhatDiffersFromTheGame) {
    GameSettings game;
    game.accessibility.defaults.shake = 80;
    PlayerOptions o;
    o.Start({&kGroup}, &game);
    CHECK(o.Get<AccessibilityOptions>() && o.Get<AccessibilityOptions>()->shake == 80);  // (ゲームの既定から始まる)
    json::Value d = Doc(o);
    CHECK(d.Get("kind").AsString() == kPlayerOptionsKind && d.Get("format").AsInt() == kPlayerOptionsFormat);
    CHECK(d.Get("groups").Members().empty());  // 何も変えていない: 組を書かない
    const uint64_t v = o.Version();
    CHECK(o.SetField("accessibility", "reduceMotion", json::Value(true)));
    CHECK(o.Version() == v + 1);
    CHECK(o.SetField("accessibility", "shake", json::Value(80.0)));  // (同じ値: 変わっていない)
    CHECK(o.Version() == v + 1);
    d = Doc(o);
    const json::Value& g = d.Get("groups").Get("accessibility");
    CHECK(g.Get("reduceMotion").AsBool() && g.Members().size() == 1);  // 変えた値だけ
    CHECK(!o.SetField("accessibility", "nothing", json::Value(1)) && !o.SetField("quality", "shake", json::Value(1)));
    CHECK(o.Field("accessibility", "reduceMotion") && o.Field("accessibility", "reduceMotion")->AsBool());
    CHECK(!o.Field("accessibility", "nothing"));
}

RM_TEST(PlayerOptions_ReadsOverTheGameDefaultsAndKeepsUnknowns) {
    GameSettings game;
    PlayerOptions o;
    o.Start({&kGroup}, &game);
    const std::string file = R"({"kind":"rm_engine.player_options","format":1,"mine":"keep",
        "groups":{"accessibility":{"shake":30,"later":7},"quality":{"lod":2}}})";
    CHECK(o.Read(file));
    CHECK(o.Get<AccessibilityOptions>()->shake == 30 && o.Get<AccessibilityOptions>()->volumeMaster == 100);  // 書いていない欄は既定
    const json::Value d = Doc(o);
    CHECK(d.Get("mine").AsString() == "keep");                                 // 一番上の知らないキー
    CHECK(d.Get("groups").Get("quality").Get("lod").AsInt() == 2);             // 入っていないプラグインの組
    CHECK(d.Get("groups").Get("accessibility").Get("later").AsInt() == 7);     // 組の中の知らないキー
    CHECK(d.Get("groups").Get("accessibility").Get("shake").AsDouble() == 30);
    // ゲームの既定を変えると、遊ぶ人が変えていない値は付いていく。
    game.accessibility.defaults.volumeMusic = 40;
    PlayerOptions again;
    again.Start({&kGroup}, &game);
    CHECK(again.Read(o.Write()));
    CHECK(again.Get<AccessibilityOptions>()->volumeMusic == 40 && again.Get<AccessibilityOptions>()->shake == 30);
    // 壊れた・新しい版のファイル: 読まない。
    std::string why;
    CHECK(!again.Read("{not json", &why) && !why.empty());
    CHECK(!again.Read(R"({"kind":"rm_engine.player_options","format":99,"groups":{}})"));
    CHECK(!again.Read(R"({"kind":"other","format":1})"));
    // 既定に戻す。
    CHECK(again.Reset("accessibility") && again.Get<AccessibilityOptions>()->shake == 100);
    CHECK(!again.Reset("quality"));
    CHECK(again.Reset());
}

RM_TEST(PlayerOptions_KeepsValuesInRange) {
    GameSettings game;
    PlayerOptions o;
    o.Start({&kGroup}, &game);
    CHECK(o.SetField("accessibility", "shake", json::Value(500.0)));
    const float shake = o.Get<AccessibilityOptions>()->shake;
    CHECK(shake <= 100);  // (型の Max)
    CHECK(o.SetField("accessibility", "shake", json::Value("text")));  // 型の合わない値: 前のまま
    CHECK(o.Get<AccessibilityOptions>()->shake == shake);
}

RM_TEST(PlayerOptions_FileAndScriptApi) {
    RuntimeRegistry reg;
    reg.BeginPlugin(accessibility::kPluginId.Id());
    accessibility::RegisterRuntime(reg);
    reg.EndPlugin();
    const auto groups = PlayerOptionGroups(reg);
    CHECK(groups.size() == 1 && std::string(groups[0]->name) == "accessibility");

    const std::filesystem::path folder = rmtest::TempPath(L"rm_test_options");
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
    GameSettings game;
    ScriptWorld w;
    w.registry = &reg;
    w.saveFolder = folder;
    CHECK(w.StartOptions(game));  // (まだファイルが無い: 既定)
    const auto* api = static_cast<const RmOptionsApi*>(ScriptOptionsPart().table);
    CHECK(api->set(&w, "accessibility", "shake", "25") == 1);
    CHECK(w.events.size() == 1 && w.events[0].name == "OptionsChanged");
    CHECK(api->set(&w, "accessibility", "volumeMusic", "50") == 1);
    CHECK(w.events.size() == 1);  // (1 フレームに 1 回)
    CHECK(api->set(&w, "accessibility", "missing", "1") == 0);
    char buf[32];
    CHECK(api->get(&w, "accessibility", "shake", buf, sizeof(buf)) > 0);
    const auto got = json::Parse(buf);  // (JSON の数: 書き方は Json.h のまま)
    CHECK(got && got->IsNumber() && got->AsDouble() == 25);
    CHECK(api->get(&w, "nothing", "shake", buf, sizeof(buf)) == 0);
    CHECK(api->save(&w) == 1);
    CHECK(std::filesystem::is_regular_file(folder / kPlayerOptionsFileName));

    ScriptWorld next;  // 次に遊ぶとき: ファイルから
    next.registry = &reg;
    next.saveFolder = folder;
    CHECK(next.StartOptions(game));
    const AccessibilityOptions* a = next.options.Get<AccessibilityOptions>();
    CHECK(a && a->shake == 25 && a->volumeMusic == 50);
    CHECK(api->reset(&next, "accessibility") == 1 && next.options.Get<AccessibilityOptions>()->shake == 100);
    std::filesystem::remove_all(folder, ec);
}

RM_TEST(Accessibility_HiddenItemsUseTheGameDefaults) {
    AccessibilitySettings game;
    game.defaults.shake = 70;
    AccessibilityOptions player;
    player.shake = 10;
    player.reduceMotion = true;
    player.volumeMusic = 20;
    AccessibilityOptions o = accessibility::EffectiveOptions(game, &player);
    CHECK(o.shake == 10 && o.reduceMotion && o.volumeMusic == 20);
    game.shown.shake = false;
    game.shown.volume = false;
    o = accessibility::EffectiveOptions(game, &player);
    CHECK(o.shake == 70 && o.reduceMotion && o.volumeMusic == 100);  // 見せない項目はゲームの既定
    o = accessibility::EffectiveOptions(game, nullptr);
    CHECK(o.shake == 70 && !o.reduceMotion);
    game.shown.shake = true;
    player.shake = 300;
    player.volumeMaster = -5;
    game.shown.volume = true;
    o = accessibility::EffectiveOptions(game, &player);
    CHECK(o.shake == 100 && o.volumeMaster == 0);  // 範囲に収める
    CHECK(accessibility::Fraction(50) == 0.5f && accessibility::Fraction(250) == 1 && accessibility::Fraction(NAN) == 1);
    CHECK(!accessibility::Describe(o).empty());
}

RM_TEST(Accessibility_ShakeScale) {
    ShakeOffset o{{2, -4, 1}, {6, 0, -2}};
    ShakeOffset h = ScaleShake(o, 0.5f);
    CHECK(h.move.x == 1 && h.move.y == -2 && h.turnDegrees.x == 3 && h.turnDegrees.z == -1);
    h = ScaleShake(o, 0);
    CHECK(h.move.x == 0 && h.move.y == 0 && h.turnDegrees.x == 0);
    h = ScaleShake(o, 7);  // (1 より大きくしない)
    CHECK(h.move.y == -4);
    CameraShake s;
    CHECK(StartShake(s, 1, 1));
    AdvanceShake(s, 0.1f);
    const ShakeOffset full = ShakeOffsetOf(s);
    SetShakeScale(0.25f);
    const ShakeOffset quarter = ShakeOffsetOf(s);
    CHECK(std::fabs(quarter.move.x - full.move.x * 0.25f) < 1e-5f && std::fabs(quarter.turnDegrees.y - full.turnDegrees.y * 0.25f) < 1e-5f);
    SetShakeScale(0);
    CHECK(ShakeOffsetOf(s).move.x == 0);
    SetShakeScale(NAN);
    CHECK(ShakeScale() == 1);
    SetReduceMotion(true);
    CHECK(ReduceMotion() && MotionSpeed() == kReducedMotionSpeed);
    ResetComfort();
    CHECK(ShakeScale() == 1 && !ReduceMotion() && MotionSpeed() == 1);
    CHECK(MotionSpeedFor(false) == 1 && MotionSpeedFor(true) > 1);
}

RM_TEST(Accessibility_TextScaleAndShownItems) {
    AccessibilitySettings game;
    game.defaults.textScale = 1.2f;
    AccessibilityOptions player;
    player.textScale = 3;  // (範囲の外: 2 に収める)
    player.subtitles = false;
    CHECK(accessibility::EffectiveOptions(game, &player).textScale == 2);
    CHECK(!accessibility::EffectiveOptions(game, &player).subtitles);
    game.shown.textScale = false;
    game.shown.subtitles = false;
    const AccessibilityOptions hidden = accessibility::EffectiveOptions(game, &player);  // 見せない項目はゲームの既定
    CHECK(std::fabs(hidden.textScale - 1.2f) < 1e-6f && hidden.subtitles);
}

RM_TEST(GameUi_TextScale_SizesAndShrinkFloor) {
    using namespace rm::game_ui;
    CHECK(ClampTextScale(0.5f) == kTextScaleMin && ClampTextScale(5) == kTextScaleMax && ClampTextScale(NAN) == 1);
    CHECK(ScaledTextSize(36, 1.5f, false) == 54 && ScaledTextSize(36, 1.5f, true) == 36);
    CHECK(ScaledTextSize(20, 9, false) == 40);  // (2 倍まで)
    CHECK(ShrinkFloor(true, 2) < 0.1f);
    CHECK(ShrinkFloor(false, 2) == 0.5f && ShrinkFloor(false, 1) == 1 && ShrinkFloor(false, 0.8f) == 1);  // 元の大きさより小さくしない
    SetTextScale(1.5f);
    CHECK(TextScale() == 1.5f);
    SetTextScale(1);
}

RM_TEST(GameUi_TextScale_GrowBox) {
    using namespace rm::game_ui;
    const UiBox box{10, 100, 200, 50};
    UiBox g = GrowBox(box, UiAnchor::Top, 30, 1000);  // 上に付く: 下へ
    CHECK(g.y == 100 && g.h == 80);
    g = GrowBox(box, UiAnchor::Bottom, 30, 1000);  // 下に付く: 上へ
    CHECK(g.y == 70 && g.h == 80);
    g = GrowBox(box, UiAnchor::Center, 30, 1000);  // 真ん中: 上下へ半分ずつ
    CHECK(g.y == 85 && g.h == 80);
    g = GrowBox(box, UiAnchor::StretchBottom, 30, 1000);
    CHECK(g.y == 70);
    g = GrowBox(box, UiAnchor::Top, 30, 60);  // 親の高さまで
    CHECK(g.h == 60);
    g = GrowBox(box, UiAnchor::Top, -5, 1000);
    CHECK(g.h == 50);
}

RM_TEST(GameUi_TextScale_FrameGrowsToItsText) {
    using namespace rm::game_ui;
    Scene s;
    s.SetComponentTypes({&reflect::TypeOf<UiCanvas>(), &reflect::TypeOf<UiRect>(), &reflect::TypeOf<UiText>()}, {});
    auto add = [&](int id, const reflect::TypeDesc& t) {
        s.AddComponent(id, t);
        return s.Find(id)->FindComponent(t.name)->value.Get();
    };
    const int canvas = s.Create("Canvas");
    static_cast<UiCanvas*>(add(canvas, reflect::TypeOf<UiCanvas>()))->scale = UiScaleMode::None;
    const int frame = s.Create("Frame", canvas);
    UiRect* fr = static_cast<UiRect*>(add(frame, reflect::TypeOf<UiRect>()));
    fr->anchor = UiAnchor::Bottom;
    fr->position = {0, -20};
    fr->size = {400, 100};
    fr->growToText = true;
    const int text = s.Create("Text", frame);
    UiRect* tr = static_cast<UiRect*>(add(text, reflect::TypeOf<UiRect>()));
    tr->anchor = UiAnchor::Stretch;
    tr->size = {-20, -20};  // (枠より 20 小さい: 380 x 80)
    add(text, reflect::TypeOf<UiText>());
    UiScreen screen;
    screen.size = {1280, 720};
    const UiTree plain = BuildUi(s, screen);
    const UiNode* f0 = plain.Find(frame);
    CHECK(f0 && f0->box.h == 100);
    // 文字は 380 の幅で 130 の高さ (枠の中の文字の箱は 80): 50 足りない → 下に付く枠は上へ 50 伸びる。
    screen.textHeight = [&](int entity, float width) -> std::optional<float> {
        if (entity == text && std::fabs(width - 380) < 1) return 130.f;
        return std::nullopt;
    };
    const UiTree grown = BuildUi(s, screen);
    const UiNode* f1 = grown.Find(frame);
    const UiNode* t1 = grown.Find(text);
    CHECK(f1 && t1 && f0);
    if (f1 && t1 && f0) {
        CHECK(std::fabs(f1->box.h - 150) < 0.01f && std::fabs(f1->box.Bottom() - f0->box.Bottom()) < 0.01f);
        CHECK(std::fabs(t1->box.h - 130) < 0.01f);
    }
    // 「文字に合わせて伸ばす」が無い枠は伸びない。
    fr->growToText = false;
    const UiTree fixedTree = BuildUi(s, screen);  // (木を残す: 消えた木の中を指すと、たまに落ちる)
    const UiNode* f2 = fixedTree.Find(frame);
    CHECK(f2 && f2->box.h == 100);
    fr->growToText = true;
    CHECK(BuildUi(s, screen).Find(frame)->box.h > 100);
}

RM_TEST(Subtitles_QueueKeepsNoRepeatsAndExpires) {
    using namespace rm::accessibility;
    SubtitleQueue q;
    q.Show("足音", "", 2);
    q.Show("足音", "", 3);  // 続けて同じ: 1 行のまま秒が延びる
    CHECK(q.Lines().size() == 1 && q.Lines()[0].left == 3);
    q.Show("足音", "犬", 1);  // 話す人が違う: 別の行
    CHECK(q.Lines().size() == 2);
    q.Show("", "犬", 1);  // 空: 足さない
    CHECK(q.Lines().size() == 2);
    q.SetMaxLines(1);  // 古い物から消える
    CHECK(q.Lines().size() == 1 && q.Lines()[0].speaker == "犬");
    q.SetMaxLines(3);
    q.Show("a", "", 0);  // 秒なし: 既定の秒
    CHECK(q.Lines().back().left == kSubtitleSeconds);
    q.Step(1.5f);
    CHECK(q.Lines().size() == 1 && q.Lines()[0].text == "a");  // (犬の 1 秒は消えた)
    CHECK(SubtitleAlpha(q.Lines()[0]) == 1);
    q.Step(kSubtitleSeconds - 1.5f - kSubtitleFade * 0.5f);
    CHECK(SubtitleAlpha(q.Lines()[0]) > 0.4f && SubtitleAlpha(q.Lines()[0]) < 0.6f);
    q.Step(1);
    CHECK(q.Lines().empty());
    CHECK(SubtitleText({"こっちだ", "隊長", 1}, true) == "隊長: こっちだ" && SubtitleText({"こっちだ", "隊長", 1}, false) == "こっちだ");
    CHECK(SubtitleText({"こっちだ", "", 1}, true) == "こっちだ");
    CHECK(SubtitleTextSize(720, 1) > SubtitleTextSize(720, 0.5f) && SubtitleTextSize(720, 99) == SubtitleTextSize(720, 2));
}

RM_TEST(Subtitles_SoundDirection) {
    using namespace rm::accessibility;
    const Vec3 ear{0, 0, 0}, forward{0, 0, 1}, up{0, 1, 0};  // 左手系: 右 +X・前 +Z
    CHECK(SoundSideOf(ear, forward, up, {5, 0, 1}, false) == SoundSide::Right);
    CHECK(SoundSideOf(ear, forward, up, {-5, 0, 1}, false) == SoundSide::Left);
    CHECK(SoundSideOf(ear, forward, up, {1, 0, 5}, false) == SoundSide::Front);
    CHECK(SoundSideOf(ear, forward, up, {1, 0, -5}, false) == SoundSide::Back);
    CHECK(SoundSideOf(ear, forward, up, {0.1f, 0, 0.1f}, false) == SoundSide::None);  // すぐそば
    CHECK(SoundSideOf(ear, forward, up, {0, 9, 0}, false) == SoundSide::None);        // 真上
    // 右を向いた聞く人: 前 (+X) の音は前、+Z の音は左。
    CHECK(SoundSideOf(ear, {1, 0, 0}, up, {5, 0, 0}, false) == SoundSide::Front);
    CHECK(SoundSideOf(ear, {1, 0, 0}, up, {0, 0, 5}, false) == SoundSide::Left);
    // 2D: 左右だけ。
    CHECK(SoundSideOf({2, 0, 0}, forward, up, {5, 10, 0}, true) == SoundSide::Right);
    CHECK(SoundSideOf({2, 0, 0}, forward, up, {-1, -10, 0}, true) == SoundSide::Left);
    CHECK(SoundSideOf({2, 0, 0}, forward, up, {2.2f, 10, 0}, true) == SoundSide::None);
    CHECK(SoundCaption("足音", SoundSide::Left) == "← [足音]" && SoundCaption("足音", SoundSide::Right) == "[足音] →");
    CHECK(SoundCaption("足音", SoundSide::Front) == "↑ [足音]" && SoundCaption("足音", SoundSide::Back) == "↓ [足音]");
    CHECK(SoundCaption("足音", SoundSide::None) == "[足音]" && SoundCaption("", SoundSide::Left).empty());
}

RM_TEST(ScreenColor_VisionMatrices) {
    // 強さ 0 は元のまま・灰色は変わらない (行の和が 1)・なし は単位行列。
    for (ColorVision v : {ColorVision::Protan, ColorVision::Deutan, ColorVision::Tritan}) {
        CHECK(IsIdentity(SimulateVision(v, 0)) && IsIdentity(CorrectVision(v, 0)));
        CHECK(!IsIdentity(SimulateVision(v, 1)) && !IsIdentity(CorrectVision(v, 1)));
        for (float s : {0.5f, 1.f}) {
            for (const ColorMatrix3& m : {SimulateVision(v, s), CorrectVision(v, s)}) {
                for (float g : {0.f, 0.25f, 1.f}) {
                    const Color o = Apply(m, Color{g, g, g, 0.5f});
                    CHECK(std::fabs(o.r - g) < 1e-3f && std::fabs(o.g - g) < 1e-3f && std::fabs(o.b - g) < 1e-3f && o.a == 0.5f);
                }
            }
        }
    }
    CHECK(IsIdentity(SimulateVision(ColorVision::None, 1)) && IsIdentity(CorrectVision(ColorVision::None, 1)));
    // 範囲の外の強さは 0..1 に収める。
    CHECK(SimulateVision(ColorVision::Deutan, 5) == SimulateVision(ColorVision::Deutan, 1));
    // P 型の真似では赤と緑が近くなり、補正の後の真似では離れる (赤と緑を見分けやすくなる)。
    const auto dist = [](Color a, Color b) { return std::fabs(a.r - b.r) + std::fabs(a.g - b.g) + std::fabs(a.b - b.b); };
    const Color red{0.8f, 0.2f, 0.1f, 1}, green{0.3f, 0.6f, 0.1f, 1};
    const ColorMatrix3 sim = SimulateVision(ColorVision::Protan, 1);
    const ColorMatrix3 fixedThenSim = Multiply(sim, CorrectVision(ColorVision::Protan, 1));
    CHECK(dist(Apply(fixedThenSim, red), Apply(fixedThenSim, green)) > dist(Apply(sim, red), Apply(sim, green)));
    // Multiply は右を先に掛ける。
    const ColorMatrix3 c = CorrectVision(ColorVision::Tritan, 1);
    const Color x = Apply(Multiply(sim, c), red), y = Apply(sim, Apply(c, red));
    CHECK(dist(x, y) < 1e-5f);
    CHECK(FinishMatrix(c, ColorVision::None) == c && FinishMatrix(c, ColorVision::Protan) == Multiply(sim, c));
}

RM_TEST(ScreenColor_Flash) {
    ScreenFlash f;
    CHECK(FlashColor(f, 0, 1).a == 0);
    StartFlash(f, Color{1, 0, 0, 1}, 0.8f, 2, 10);
    CHECK(std::fabs(FlashColor(f, 10, 1).a - 0.8f) < 1e-5f && FlashColor(f, 10, 1).r == 1);
    CHECK(std::fabs(FlashColor(f, 11, 1).a - 0.4f) < 1e-5f);  // 半分で半分
    CHECK(std::fabs(FlashColor(f, 11, 0.5f).a - 0.2f) < 1e-5f);  // 点滅を弱める 50%
    CHECK(FlashColor(f, 11, 0).a == 0 && FlashColor(f, 12, 1).a == 0 && FlashColor(f, 9, 1).a == 0);
    StartFlash(f, Color{1, 1, 1, 1}, 9, 1000, 0);  // 強さ 1・秒 60 まで
    CHECK(f.strength == 1 && f.seconds == 60);
    StartFlash(f, Color{1, 1, 1, 1}, 1, 0, 0);  // 秒 0: 止める
    CHECK(FlashColor(f, 0, 1).a == 0);
    SetFlashScale(2);
    CHECK(FlashScale() == 1);
    SetFlashScale(0.3f);
    CHECK(FlashScale() == 0.3f);
    SetScreenColor(CorrectVision(ColorVision::Deutan, 1));
    ResetScreenFinish();
    CHECK(FlashScale() == 1 && IsIdentity(ScreenColor()));
}

RM_TEST(ScreenColor_ScriptFlashAndPlayerItems) {
    // rm::Screen::Flash は ScriptWorld::flash に (時間の倍率を掛けない秒で)。
    ScriptWorld world;
    world.unscaledTime = 5;
    const auto* api = static_cast<const RmScreenApi*>(ScriptScreenPart().table);
    CHECK(std::string(ScriptScreenPart().name) == RM_PART_SCREEN);
    api->flash(&world, 1, 1, 1, 1, 0.5f, 1);
    CHECK(world.flash.start == 5 && std::fabs(FlashColor(world.flash, 5.5, 1).a - 0.25f) < 1e-5f);
    // 遊ぶ人の点滅と色覚: 見せない項目はゲームの既定。範囲の外は収める。
    AccessibilitySettings game;
    game.defaults.flash = 40;
    AccessibilityOptions player;
    player.flash = 250;
    player.colorVision = ColorVision::Deutan;
    player.colorStrength = -5;
    AccessibilityOptions o = accessibility::EffectiveOptions(game, &player);
    CHECK(o.flash == 100 && o.colorVision == ColorVision::Deutan && o.colorStrength == 0);
    CHECK(accessibility::Describe(o).find("点滅 100%・色覚の補正 D 型 0%") != std::string::npos);
    game.shown.flash = false;
    game.shown.colorVision = false;
    o = accessibility::EffectiveOptions(game, &player);
    CHECK(o.flash == 40 && o.colorVision == ColorVision::None);
    CHECK(accessibility::Describe(o).find("色覚の補正 なし") != std::string::npos);
}

RM_TEST(Input_ToggleLatch) {
    // 押した瞬間だけ切り替わる (押し続けても 1 回)。
    ToggleLatch t;
    StepToggle(t, true);
    CHECK(t.on && !t.before);  // 押した: オン (Pressed)
    StepToggle(t, true);
    CHECK(t.on && t.before);   // 押し続け: オンのまま
    StepToggle(t, false);
    CHECK(t.on);               // 離した: オンのまま
    StepToggle(t, true);
    CHECK(!t.on && t.before);  // もう一度押した: オフ (Released)
    StepToggle(t, false);
    CHECK(!t.on && !t.before);
    CHECK(SplitNames(" Run, Crouch ,,Run,\tAim") == std::vector<std::string>({"Run", "Crouch", "Aim"}));
    CHECK(SplitNames("").empty());
    InputAction run{"Run", {}, true}, jump{"Jump", {}, false};
    const std::vector<std::string> names{"Run", "Jump"};
    CHECK(IsToggled(run, names) && !IsToggled(jump, names));  // 「切り替えにできる」のアクションだけ
    CHECK(!IsToggled(run, std::vector<std::string>{}));
    CHECK(FindAction(DefaultInputActions(), "Run")->toggleable);
}

RM_TEST(Input_ToggleInScripts) {
    // ScriptWorld: 遊ぶ人が Run を切り替えに → rm::Input::Down("Run") は押すたびにオン / オフ。
    ScriptWorld world;
    const std::vector<InputAction> actions = DefaultInputActions();
    world.actions = &actions;
    InputFrame frame;
    world.readInput = [&] { return frame; };
    world.StartInput();
    SetToggleActions("Run");
    const InputAction* run = world.Action("Run");
    CHECK(run != nullptr);
    frame.keys[static_cast<size_t>(InputControl::Shift)] = 1;
    world.ReadInput();
    CHECK(world.Toggle(*run, -1) && world.Toggle(*run, -1)->on);
    frame.keys[static_cast<size_t>(InputControl::Shift)] = 0;
    world.ReadInput();
    CHECK(world.Toggle(*run, -1)->on);  // 離してもオン
    frame.keys[static_cast<size_t>(InputControl::Shift)] = 1;
    world.ReadInput();
    CHECK(!world.Toggle(*run, -1)->on);
    // 切り替えをやめた: 押しっぱなしに戻る。
    SetToggleActions("");
    world.ReadInput();
    CHECK(world.Toggle(*run, -1) == nullptr);
    ResetComfort();
}

RM_TEST(Accessibility_ToggleActionsItem) {
    AccessibilitySettings game;
    AccessibilityOptions player;
    player.toggleActions = "Run, Crouch";
    CHECK(accessibility::EffectiveOptions(game, &player).toggleActions == "Run, Crouch");
    CHECK(accessibility::Describe(accessibility::EffectiveOptions(game, &player)).find("・切り替え Run, Crouch") != std::string::npos);
    game.shown.toggle = false;
    CHECK(accessibility::EffectiveOptions(game, &player).toggleActions.empty());
    CHECK(accessibility::Describe(accessibility::EffectiveOptions(game, &player)).find("・切り替え なし") != std::string::npos);
}
