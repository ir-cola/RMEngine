// デバッグコンソール (plugins/rm_engine/debug_console。docs/DEBUG_CONSOLE.md) のテスト: 語の分け方・コマンドの名前と別名・
// 履歴・補う・絞る (Console.h)、はじめからあるコマンド (Commands.h)、サービスの開く・閉じる・打つ・キーボードを取る
// (ConsoleService.h)、スクリプトの部品 (足したスクリプトと一緒に消える・止まったコマンド: ScriptConsole.h)。

#include "Test.h"

#include "base/Log.h"
#include "core/RuntimeRegistry.h"
#include "rm_engine/debug_console/runtime/Commands.h"
#include "rm_engine/debug_console/runtime/Console.h"
#include "rm_engine/debug_console/runtime/ConsoleService.h"
#include "rm_engine/debug_console/runtime/Id.h"
#include "rm_engine/debug_console/runtime/ScriptConsole.h"
#include "rm_engine/debug_console/runtime/sdk/RMConsoleAbi.h"
#include "rm_engine/game_production/runtime/DebugDraw.h"
#include "rm_engine/game_production/runtime/GameSettings.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <windows.h>

#include <string>
#include <vector>

using namespace rm;
using namespace rm::debug_console;

namespace {

const ConsoleLine& Last(const Console& c) { return c.Lines().back(); }

bool HasLine(const Console& c, std::string_view part) {
    for (const ConsoleLine& l : c.Lines()) {
        if (l.text.find(part) != std::string::npos) return true;
    }
    return false;
}

}  // namespace

RM_TEST(DebugConsole_SplitArgs) {
    CHECK((SplitArgs("  timescale   0.5 ") == std::vector<std::string>{"timescale", "0.5"}));
    CHECK((SplitArgs("global name \"two words\" x") == std::vector<std::string>{"global", "name", "two words", "x"}));
    {
        const std::string_view line = R"(say "a \"b\" c\\")";
        const std::vector<std::string> want{"say", "a \"b\" c\\"};
        CHECK(SplitArgs(line) == want);
    }
    CHECK((SplitArgs("say \"open") == std::vector<std::string>{"say", "open"}));  // 閉じない ": 行の終わりまで
    CHECK((SplitArgs("say \"\"") == std::vector<std::string>{"say", ""}));        // 空の語
    CHECK(SplitArgs(" \t ").empty());
    CHECK((SplitArgs("時間 2") == std::vector<std::string>{"時間", "2"}));
    CHECK(JoinArgs(std::vector<std::string>{"1,", "2,", "3"}) == "1, 2, 3");
    CHECK(ParseOnOff("ON") == true && ParseOnOff("オフ") == false && ParseOnOff("0") == false && !ParseOnOff("maybe"));
}

RM_TEST(DebugConsole_CommandsNamesAndAliases) {
    Console c;
    int ran = 0;
    std::vector<std::string> got;
    const CommandFn fn = [&](Console&, std::span<const std::string> a) {
        ++ran;
        got.assign(a.begin(), a.end());
    };
    CHECK(c.Add({.name = "heal", .alias = "回復", .help = "HP", .run = fn}));
    std::string why;
    CHECK(!c.Add({.name = "HEAL", .run = fn}, &why) && !why.empty());      // 大文字小文字は同じ名前
    CHECK(!c.Add({.name = "other", .alias = "回復", .run = fn}, &why));     // 別名がぶつかる
    CHECK(!c.Add({.name = "9lives", .run = fn}, &why));                    // 数字から始まる
    CHECK(!c.Add({.name = "two words", .run = fn}, &why));
    CHECK(!c.Add({.name = "bad", .alias = "空 白", .run = fn}, &why));
    CHECK(!c.Add({.name = "empty"}, &why));                                 // 中身が無い
    CHECK(c.Add({.name = "player.hp", .run = fn}));                        // . _ - は使える
    CHECK(c.Find("Heal") && c.Find("回復") == c.Find("heal") && !c.Find("回"));
    CHECK(c.Run("HEAL 5 \"a b\"", true) && ran == 1 && (got == std::vector<std::string>{"5", "a b"}));
    CHECK(c.Lines().size() == 1 && Last(c).kind == LineKind::Input && Last(c).text == "> HEAL 5 \"a b\"");
    CHECK(c.Run("回復", false) && ran == 2 && got.empty() && c.Lines().size() == 1);  // echo なし
    CHECK(!c.Run("nothing", true) && Last(c).kind == LineKind::Fail);
    CHECK(!c.Run("   ", true));
    CHECK(c.Remove("回復") && !c.Find("heal") && !c.Remove("heal"));
}

RM_TEST(DebugConsole_CommandRemovesItselfWhileRunning) {
    Console c;
    int ran = 0;
    std::string kept = "x";
    c.Add({.name = "once", .run = [&ran, kept](Console& con, std::span<const std::string>) {
               con.Remove("once");  // (中身が消えても、呼んでいる間は写しが生きている)
               ran += kept == "x" ? 1 : 100;
           }});
    CHECK(c.Run("once", false) && ran == 1 && !c.Find("once"));
}

RM_TEST(DebugConsole_OwnersAndPrint) {
    Console c;
    const int a = 0, b = 0;
    const CommandFn fn = [](Console&, std::span<const std::string>) {};
    c.Add({.name = "mine", .run = fn});
    c.Add({.name = "fromA", .run = fn, .owner = &a});
    c.Add({.name = "fromA2", .run = fn, .owner = &a});
    c.Add({.name = "fromB", .run = fn, .owner = &b});
    CHECK(c.RemoveOwnedBy(&a) == 2 && c.Find("fromB") && c.Find("mine"));
    CHECK(c.RemoveOwnedBy(nullptr) == 1 && !c.Find("fromB") && c.Find("mine"));  // null: スクリプトのもの全部
    c.SetClock(3);
    c.Print(LineKind::Warn, "one\r\ntwo\n");
    CHECK(c.Lines().size() == 3 && c.Lines()[0].text == "one" && c.Lines()[1].text == "two" && c.Lines()[2].text.empty());
    CHECK(c.Lines()[0].kind == LineKind::Warn && c.Lines()[0].time == 3);
    for (size_t i = 0; i < Console::kMaxLines + 10; ++i) c.Print(LineKind::Info, "x");
    CHECK(c.Lines().size() == Console::kMaxLines);
    c.Clear();
    CHECK(c.Lines().empty());
}

RM_TEST(DebugConsole_History) {
    Console c;
    c.Add({.name = "a", .run = [](Console&, std::span<const std::string>) {}});
    CHECK(!c.HistoryBack("typing"));  // まだ何も打っていない
    c.Submit("a 1");
    c.Submit("a 2");
    c.Submit("a 2");  // 続けて同じ行: 1 つ
    c.Submit("zzz");  // 知らないコマンドも履歴には残る (打ち間違いを直せるように)
    CHECK(c.History().size() == 3);
    CHECK(c.HistoryBack("draft") == std::optional<std::string>("zzz"));
    CHECK(c.HistoryBack("ignored") == std::optional<std::string>("a 2"));
    CHECK(c.HistoryBack("") == std::optional<std::string>("a 1"));
    CHECK(!c.HistoryBack(""));  // 一番前
    CHECK(c.HistoryForward() == std::optional<std::string>("a 2"));
    CHECK(c.HistoryForward() == std::optional<std::string>("zzz"));
    CHECK(c.HistoryForward() == std::optional<std::string>("draft"));  // 打っていた途中の行に戻る
    CHECK(!c.HistoryForward());
}

RM_TEST(DebugConsole_Complete) {
    Console c;
    const CommandFn fn = [](Console&, std::span<const std::string>) {};
    c.Add({.name = "timescale", .alias = "時間", .run = fn});
    c.Add({.name = "physics.lines", .alias = "物理の線", .run = fn});
    c.Add({.name = "pause", .run = fn});
    CHECK(c.Complete("ti") == "timescale ");
    CHECK(c.Complete("TI") == "timescale ");
    CHECK(c.Complete("時") == "時間 ");
    CHECK(c.Complete("物") == "物理の線 ");
    CHECK(c.Complete("p") == "p");  // p: pause と physics.lines (共通の所はもう打ってある)
    CHECK(Last(c).kind == LineKind::Reply && Last(c).text.find("pause") != std::string::npos && Last(c).text.find("physics.lines") != std::string::npos);
    c.Add({.name = "physics.speed", .run = fn});
    CHECK(c.Complete("ph") == "physics.");  // 共通の所まで
    CHECK(c.Complete("x") == "x");          // 候補なし: そのまま
    CHECK(c.Complete("timescale 0") == "timescale 0");  // 空白の後: 補わない
}

RM_TEST(DebugConsole_Filter) {
    Console c;
    const ConsoleLine info{LineKind::Info, "Enemy spawned"}, warn{LineKind::Warn, "enemy slow"}, err{LineKind::Error, "player died"};
    const ConsoleLine input{LineKind::Input, "> filter"}, reply{LineKind::Reply, "ok"};
    CHECK(c.Shown(info) && c.Shown(warn) && c.Shown(err));
    c.SetFilter(LogFilter::Warn, "");
    CHECK(!c.Shown(info) && c.Shown(warn) && c.Shown(err) && c.Shown(input) && c.Shown(reply));
    c.SetFilter(LogFilter::Error, "");
    CHECK(!c.Shown(warn) && c.Shown(err));
    c.SetFilter(LogFilter::All, "ENEMY");  // 文字は大文字小文字を同じに
    CHECK(c.Shown(info) && c.Shown(warn) && !c.Shown(err) && c.Shown(reply));
}

namespace {

int gLineCalls = 0;
void FakeLines(const game_production::Scene&, game_production::DebugDraw& out) {
    ++gLineCalls;
    out.Add(game_production::DebugSpace::Space2D, {0, 0, 0}, {1, 1, 0}, {1, 1, 1, 1}, 0);
}

struct Builtins {
    Console console;
    ConsoleState state;
    game_production::ScriptWorld world;
    game_production::DebugDraw lines;
    game_production::Scene scene;
    Builtins() {
        state.world = &world;
        state.lines.push_back({"physics", "物理", &FakeLines});
        world.hostLines = &lines;
        AddBuiltins(console, state);
    }
};

}  // namespace

RM_TEST(DebugConsole_Builtins_TimeAndPause) {
    Builtins b;
    CHECK(b.console.Run("timescale 0.25", true) && b.world.timeScale == 0.25f);
    CHECK(b.console.Run("時間 abc", true) && Last(b.console).kind == LineKind::Fail && b.world.timeScale == 0.25f);
    CHECK(b.console.Run("timescale 1000", true) && b.world.timeScale == 100.f);  // ClampTimeScale: 上限
    b.console.Run("timescale 2", true);
    CHECK(b.console.Run("pause", true) && b.world.timeScale == 0.f);
    CHECK(b.console.Run("一時停止", true) && b.world.timeScale == 2.f);  // 前の倍率に戻る
    b.console.Run("timescale", true);
    CHECK(Last(b.console).text == "時間の倍率: 2");
    ConsoleState none;  // ゲームが動いていない
    Console c;
    AddBuiltins(c, none);
    c.Run("pause", true);
    CHECK(Last(c).kind == LineKind::Fail);
}

RM_TEST(DebugConsole_Builtins_GlobalsAndScenes) {
    Builtins b;
    using game_production::GlobalType;
    const std::vector<game_production::GlobalVariable> vars{{"coins", GlobalType::Int, "3"}, {"spawn", GlobalType::Vec3, "1, 2, 3"}};
    b.world.globals.Reset(vars);
    b.console.Run("global", true);
    CHECK(HasLine(b.console, "coins = 3") && HasLine(b.console, "spawn = 1, 2, 3"));
    CHECK(b.console.Run("変数 coins 10", true) && b.world.globals.Find("coins")->v[0] == 10);
    CHECK(b.console.Run("global spawn 4, 5, 6", true) && b.world.globals.Find("spawn")->v[2] == 6);  // 分かれた語をつなぐ
    b.console.Run("global coins many", true);
    CHECK(Last(b.console).kind == LineKind::Fail && b.world.globals.Find("coins")->v[0] == 10);
    b.console.Run("global nothing", true);
    CHECK(Last(b.console).kind == LineKind::Fail);

    b.world.sceneNames = {"Title", "Stage 1"};
    b.world.sceneIndex = 0;
    b.console.Run("scene", true);
    CHECK(HasLine(b.console, "1 Title  (今)") && HasLine(b.console, "2 Stage 1"));
    CHECK(b.console.Run("scene \"Stage 1\"", true) && b.world.sceneAsked == 1);
    b.console.Run("scene 1", true);
    CHECK(Last(b.console).kind == LineKind::Fail && b.world.sceneAsked == 1);  // 切り替えの途中は頼めない
    b.console.Run("シーン Nowhere", true);
    CHECK(Last(b.console).kind == LineKind::Fail);
}

RM_TEST(DebugConsole_Builtins_LinesFpsFilter) {
    Builtins b;
    gLineCalls = 0;
    DrawSwitchedLines(b.state, b.scene);
    CHECK(gLineCalls == 0 && b.lines.Lines().empty());
    CHECK(b.console.Run("物理の線", true) && b.state.lines[0].on);  // 別名で・何も書かなければ切り替え
    DrawSwitchedLines(b.state, b.scene);
    CHECK(gLineCalls == 1 && b.lines.Lines().size() == 1);
    b.console.Run("physics.lines off", true);
    CHECK(!b.state.lines[0].on);
    b.console.Run("lines physics on", true);
    CHECK(b.state.lines[0].on);
    b.console.Run("線 物理 off", true);
    CHECK(!b.state.lines[0].on);
    b.console.Run("lines physics maybe", true);
    CHECK(Last(b.console).kind == LineKind::Fail);
    // スクリプトの線 (書き出したゲーム: rm::Debug の行き先が無い) を、線の置き場に向ける
    CHECK(b.world.debug == nullptr);
    b.console.Run("lines script on", true);
    CHECK(b.world.debug == &b.lines && b.state.scriptLines);
    b.console.Run("lines script off", true);
    CHECK(b.world.debug == nullptr && !b.state.scriptLines);
    // エディターの Play: いつも出ている (変えない)
    game_production::DebugDraw editor;
    b.world.debug = &editor;
    b.console.Run("lines script off", true);
    CHECK(b.world.debug == &editor);
    b.console.Run("fps", true);
    CHECK(b.state.showFps);
    b.console.Run("FPS off", true);
    CHECK(!b.state.showFps);
    b.console.Run("filter error enemy", true);
    CHECK(b.console.FilterLevel() == LogFilter::Error && b.console.FilterText() == "enemy");
    b.console.Run("絞る", true);
    CHECK(b.console.FilterLevel() == LogFilter::All && b.console.FilterText().empty());
    b.console.Run("help", true);
    CHECK(HasLine(b.console, "timescale (時間)") && HasLine(b.console, "physics.lines (物理の線)"));
}

namespace {

// サービス (登録から)。キーとホストが集めた文字を手で渡す。
struct Play {
    RuntimeRegistry registry;
    game_production::GameSettings settings;
    game_production::PlayServices services;
    game_production::Scene scene;
    game_production::ScriptWorld world;
    game_production::DebugDraw lines;
    Play() {
        const PluginId ids[] = {kPluginId.Id()};
        RegisterRuntimeParts(registry, ids);
        game_production::PlayHost host;
        host.registry = &registry;
        host.settings = &settings;
        host.silent = true;
        services.Start(std::move(host));
        world.scene = &scene;
        world.services = &services;
        world.hostLines = &lines;
        world.parts = game_production::ScriptApiParts(registry);
    }
    // サービスを世界より先に消す (本物のホストと同じ順。GamePlayer・GameSoftware は世界を先に持つ)。
    // メンバーの順のまま消すと世界が先に消え、コンソールが消えるときに消えた世界の vector を触っていた
    // (Debug で「vector erase iterator outside range」。2026-12-11)。
    ~Play() { services.Stop(); }
    Play(const Play&) = delete;
    Play& operator=(const Play&) = delete;
    ConsoleService& Console() { return *static_cast<ConsoleService*>(services.Find(kConsoleServiceName)); }
    // 1 フレーム: `keys` を押している (前のフレームのものは rawBefore に)。
    game_production::TextInputAsk Frame(std::initializer_list<int> keys, const ui::TypedText* typed = nullptr) {
        world.rawBefore = world.rawNow;
        world.rawNow = {};
        for (int k : keys) world.rawNow.keys[static_cast<size_t>(k)] = 1;
        world.unscaledDt = 0.016f;
        game_production::PlayFrame f{scene, 0, 0.016f};
        f.world = &world;
        f.typed = typed;
        game_production::TextInputAsk ask;
        f.textInput = &ask;
        services.Frame(f);
        return ask;
    }
};

}  // namespace

RM_TEST(DebugConsole_Service_OpenTypeClose) {
    Play p;
    ConsoleService& s = p.Console();
    p.Frame({});
    CHECK(!s.IsOpen() && !p.world.keyboardTaken);
    // ` (既定のキー) を押したフレーム: 開く。そのフレームの文字 (` そのもの) は捨てる
    ui::TypedText first;
    first.chars = L"`";
    auto ask = p.Frame({0xC0}, &first);
    CHECK(s.IsOpen() && p.world.keyboardTaken && ask.want && s.Edit().Text().empty());
    CHECK(ask.h > 0 && ask.y > 360);  // 入力の行は画面の下 (IME の窓の場所)
    p.Frame({0xC0});  // 押したまま: 閉じない
    CHECK(s.IsOpen());
    ui::TypedText typed;
    typed.chars = L"timescale 0.5\t";
    typed.keys = {{ui::Key::Enter}};
    p.Frame({'T'}, &typed);
    CHECK(p.world.timeScale == 0.5f && s.Edit().Text().empty() && s.GetConsole().History().size() == 1);
    // ↑ で前の行、Esc で消す、もう一度 Esc で閉じる
    ui::TypedText up;
    up.keys = {{ui::Key::Up}};
    p.Frame({}, &up);
    CHECK(s.Edit().Text() == L"timescale 0.5");
    ui::TypedText esc;
    esc.keys = {{ui::Key::Escape}};
    p.Frame({}, &esc);
    CHECK(s.IsOpen() && s.Edit().Text().empty());
    ask = p.Frame({0x1B}, &esc);
    CHECK(!s.IsOpen() && !ask.want && p.world.keyboardTaken);  // 閉じても、Esc を離すまでキーはゲームに渡さない
    p.Frame({});
    CHECK(!p.world.keyboardTaken);
    // 開いたまま: 開くキーでも閉じる
    p.Frame({0xC0});
    p.Frame({});
    p.Frame({0xC0});
    CHECK(!s.IsOpen());
    // ゲームの設定で開くキーを変える
    p.settings.debugConsole.key = game_production::InputControl::F1;
    p.Frame({});
    p.Frame({0xC0});
    CHECK(!s.IsOpen());
    p.Frame({VK_F1});
    CHECK(s.IsOpen());
}

RM_TEST(DebugConsole_Service_LogsAndLines) {
    Play p;
    ConsoleService& s = p.Console();
    log::Warn("デバッグコンソールのテスト: 警告");
    p.Frame({});
    bool seen = false;
    for (const ConsoleLine& l : s.GetConsole().Lines()) seen |= l.kind == LineKind::Warn && l.text == "デバッグコンソールのテスト: 警告";
    CHECK(seen);
    // 開いている間に来たログも、閉じてから来たものも行になる (スレッドをまたいでも: AnyThread のシンク)
    s.SetOpen(true);
    CHECK(s.IsOpen());
}

namespace {

struct ScriptCalls {
    int ran = 0, released = 0;
    std::vector<std::string> args;
};

void ScriptRun(void* user, uint32_t argc, const char* const* argv) {
    auto* c = static_cast<ScriptCalls*>(user);
    ++c->ran;
    c->args.assign(argv, argv + argc);
}
void ScriptRelease(void* user) { ++static_cast<ScriptCalls*>(user)->released; }
void ScriptCrash(void*, uint32_t, const char* const*) { RaiseException(0xE0001234, 0, 0, nullptr); }

}  // namespace

RM_TEST(DebugConsole_ScriptPart_LivesWithTheScript) {
    Play p;
    const auto* api = static_cast<const RmConsoleApi*>(
        game_production::FindScriptApiPart(p.world.parts, RM_PART_CONSOLE, RM_PART_CONSOLE_VERSION));
    CHECK(api != nullptr);
    if (!api) return;
    p.Frame({});
    const int scriptA = 0, scriptB = 0;
    ScriptCalls a, b, bad;
    p.world.currentScript = &scriptA;
    CHECK(api->add(&p.world, "heal", "回復", "HP", &ScriptRun, &a, &ScriptRelease) == 1);
    CHECK(api->add(&p.world, "heal", "", "", &ScriptRun, &bad, &ScriptRelease) == 0 && bad.released == 1);  // 足せない: すぐ片付ける
    CHECK(api->add(&p.world, "help", "", "", &ScriptRun, &bad, &ScriptRelease) == 0 && bad.released == 2);  // はじめからあるもの
    p.world.currentScript = &scriptB;
    CHECK(api->add(&p.world, "boom", "", "", &ScriptCrash, &b, &ScriptRelease) == 1);
    p.world.currentScript = nullptr;
    CHECK(api->run(&p.world, "回復 7 \"x y\"") == 1 && a.ran == 1 && (a.args == std::vector<std::string>{"7", "x y"}));
    CHECK(api->run(&p.world, "nothing") == 0);
    api->print(&p.world, 2, "from script");
    CHECK(Last(p.Console().GetConsole()).kind == LineKind::Fail && Last(p.Console().GetConsole()).text == "from script");
    CHECK(api->isOpen(&p.world) == 0);
    CHECK(api->remove(&p.world, "timescale") == 0);  // はじめからあるものは外せない
    // 止まったコマンド: 外し、理由を出す (壊れたかもしれない DLL のデータは放さない)
    CHECK(api->run(&p.world, "boom") == 1 && !p.Console().GetConsole().Find("boom") && b.released == 0);
    CHECK(HasLine(p.Console().GetConsole(), "コマンド boom の中で止まりました"));
    // 足したスクリプトが終わる: そのコマンドが消え、DLL の関数で片付ける
    p.world.ScriptEnded(&scriptB);
    CHECK(p.Console().GetConsole().Find("heal") && a.released == 0);
    p.world.ScriptEnded(&scriptA);
    CHECK(!p.Console().GetConsole().Find("heal") && a.released == 1);
    // ゲームの終わり (全部): 持ち主の分からないものも
    ScriptCalls c;
    CHECK(api->add(&p.world, "loose", "", "", &ScriptRun, &c, &ScriptRelease) == 1);
    p.world.AllScriptsEnded();
    CHECK(!p.Console().GetConsole().Find("loose") && c.released == 1);
    // サービスが消える前に足したものは、サービスと一緒に片付ける
    ScriptCalls d;
    CHECK(api->add(&p.world, "late", "", "", &ScriptRun, &d, &ScriptRelease) == 1);
    p.services.Stop();
    CHECK(d.released == 1 && p.world.scriptEndWatches.empty() && !p.world.keyboardTaken);
    // サービスが無い (書き出しで入れなかったゲームと同じ): 0 で、すぐ片付ける
    ScriptCalls e;
    CHECK(api->add(&p.world, "none", "", "", &ScriptRun, &e, &ScriptRelease) == 0 && e.released == 1);
}
