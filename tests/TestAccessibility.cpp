// アクセシビリティのテスト (docs/ACCESSIBILITY.md): 遊ぶ人の設定のファイル (game_production/runtime/PlayerOptions)・
// スクリプトの rm::Options (ScriptOptions)・効かせる値 (accessibility/runtime/Effective)・揺れの倍率 (CameraShake)・
// 動きを減らす (PlayerComfort)。

#include "Test.h"

#include "base/Json.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/accessibility/runtime/Effective.h"
#include "rm_engine/accessibility/runtime/Id.h"
#include "rm_engine/accessibility/runtime/Register.h"
#include "rm_engine/game_production/runtime/CameraShake.h"
#include "rm_engine/game_production/runtime/PlayerComfort.h"
#include "rm_engine/game_production/runtime/PlayerOptions.h"
#include "rm_engine/game_production/runtime/ScriptOptions.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/sdk/RMOptionsAbi.h"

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
