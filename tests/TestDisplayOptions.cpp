// 遊ぶ人の設定の「画面」(game_production/runtime/DisplayOptions.h。docs/NEXT_DESIGN.md 20-2): 既定・残し方・大きさの一覧・スクリプトの表。
// 窓が本当に変わるかは tools/check_export.ps1 の player_options。

#include "Test.h"

#include "base/Json.h"
#include "core/RuntimeRegistry.h"
#include "platform/Window.h"
#include "rm_engine/game_production/runtime/DisplayOptions.h"
#include "rm_engine/game_production/runtime/Input.h"
#include "rm_engine/game_production/runtime/PlayerOptions.h"
#include "rm_engine/game_production/runtime/ScriptOptions.h"
#include "rm_engine/game_production/runtime/Scripts.h"
#include "rm_engine/game_production/runtime/sdk/RMOptionsAbi.h"

#include <algorithm>
#include <filesystem>
#include <string>

using namespace rm;
using namespace rm::game_production;

RM_TEST(DisplayOptions_StartFromTheGameSettingsAndKeepOnlyChanges) {
    GameSettings game;
    game.display.mode = ScreenMode::Borderless;
    game.display.width = 1600;
    game.display.height = 900;
    game.display.vsync = false;
    game.targetFps = 120;
    PlayerOptions o;
    o.Start({&DisplayPlayerOptions()}, &game);
    DisplayOptions d = DisplayOf(game, &o);
    CHECK(d.mode == ScreenMode::Borderless && d.width == 1600 && d.height == 900 && !d.vsync && d.targetFps == 120);
    CHECK(json::Parse(o.Write())->Get("groups").Members().empty());

    CHECK(o.SetField("display", "mode", json::Value("Windowed")));
    CHECK(o.SetField("display", "width", json::Value(1280.0)));  // (rm::Options::SetNumber は小数の文字で渡す)
    CHECK(o.SetField("display", "targetFps", json::Value(9999.0)));
    d = DisplayOf(game, &o);
    CHECK(d.mode == ScreenMode::Windowed && d.width == 1280 && d.targetFps == 240);
    PlayerOptions next;
    next.Start({&DisplayPlayerOptions()}, &game);
    CHECK(next.Read(o.Write()));
    CHECK(DisplayOf(game, &next).mode == ScreenMode::Windowed && DisplayOf(game, &next).height == 900);
    CHECK(DisplayOf(game, nullptr).mode == ScreenMode::Borderless);  // 読んでいない: ゲームの設定
}

RM_TEST(DisplayOptions_SizesFitTheMonitorAndIncludeTheGames) {
    DisplaySettings game;
    game.width = 1000;
    game.height = 700;
    const std::vector<ScreenSize> s = WindowSizes({1900, 1000}, game);
    CHECK(std::find(s.begin(), s.end(), ScreenSize{1000, 700}) != s.end());
    CHECK(s.front() == ScreenSize({640, 360}) && s.back() == ScreenSize({1600, 900}));
    CHECK(std::is_sorted(s.begin(), s.end(), [](const ScreenSize& a, const ScreenSize& b) { return a.width < b.width; }));
    game.width = 1280;
    game.height = 720;
    const std::vector<ScreenSize> none = WindowSizes({0, 0}, game);
    CHECK(none.size() == 1 && none[0] == ScreenSize({1280, 720}));  // 入らなくてもゲームの大きさは選べる
    const std::vector<ScreenSize> big = WindowSizes({4000, 2200}, game);
    CHECK(std::count(big.begin(), big.end(), ScreenSize{1280, 720}) == 1 && big.back() == ScreenSize({3840, 2160}));
}

RM_TEST(DisplayOptions_ScriptTable) {
    GameSettings game;
    ScriptWorld w;
    w.options.Start({&DisplayPlayerOptions()}, &game);
    const auto* api = static_cast<const RmOptionsApi*>(ScriptOptionsPart().table);
    CHECK(api->screenSizes(&w, nullptr, nullptr, 0) == 0);  // ホストが入れていない
    w.screenSizes = [&] { return WindowSizes({1400, 800}, game.display); };
    int32_t width[2]{}, height[2]{};
    CHECK(api->screenSizes(&w, width, height, 2) == 4);  // 640・960・1280・1366
    CHECK(width[0] == 640 && height[0] == 360 && width[1] == 960 && height[1] == 540);
    CHECK(api->set(&w, "display", "mode", "\"Fullscreen\"") == 1 && api->set(&w, "display", "height", "600.000000") == 1);
    const DisplayOptions d = DisplayOf(game, &w.options);
    CHECK(d.mode == ScreenMode::Fullscreen && d.height == 600);
    CHECK(api->reset(&w, "display") == 1 && DisplayOf(game, &w.options).mode == ScreenMode::Windowed);
}

RM_TEST(DisplayOptions_AltEnterTogglesAndSavesOnlyTheMode) {
    CHECK(ToggledMode(ScreenMode::Windowed, ScreenMode::Borderless) == ScreenMode::Borderless);
    CHECK(ToggledMode(ScreenMode::Windowed, ScreenMode::Windowed) == ScreenMode::Fullscreen);  // (前の全画面が無い)
    CHECK(ToggledMode(ScreenMode::Borderless, ScreenMode::Fullscreen) == ScreenMode::Windowed);
    CHECK(ToggledMode(ScreenMode::Fullscreen, ScreenMode::Fullscreen) == ScreenMode::Windowed);

    // 1 つの欄だけを書く: ほかの、まだ残していない変更は options.json に入らない。
    RuntimeRegistry registry;
    registry.BeginPlugin({"rm_engine", "game_production"});
    registry.Contribute(kPlayerOptionPoint, DisplayPlayerOptions());
    registry.EndPlugin();
    const std::filesystem::path dir = rmtest::TempPath(L"rm_alt_enter");
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    GameSettings game;
    ScriptWorld w;
    w.registry = &registry;
    w.saveFolder = dir;
    CHECK(w.StartOptions(game));
    CHECK(w.options.SetField("display", "targetFps", json::Value(144.0)) && w.SaveOptions());
    CHECK(w.options.SetField("display", "width", json::Value(1600.0)) && w.options.SetField("display", "mode", json::Value("Fullscreen")));
    CHECK(w.SaveOption("display", "mode") && !w.SaveOption("display", "nothing"));
    CHECK(DisplayOf(game, &w.options).width == 1600);  // (今の値はそのまま)
    ScriptWorld next;
    next.registry = &registry;
    next.saveFolder = dir;
    CHECK(next.StartOptions(game));
    const DisplayOptions d = DisplayOf(game, &next.options);
    CHECK(d.mode == ScreenMode::Fullscreen && d.targetFps == 144 && d.width == game.display.width);
    std::filesystem::remove_all(dir, ec);
}

RM_TEST(Input_AltEnterIsNotTheGamesEnter) {
    AltEnter state;
    auto enter = [&](bool down, bool alt, bool message) {  // このフレームでゲームに見える Enter
        InputFrame f;
        f.keys[VK_RETURN] = down ? 1 : 0;
        f.keys[VK_MENU] = alt ? 1 : 0;
        HideAltEnter(state, f, message);
        return f.keys[VK_RETURN] != 0;
    };
    CHECK(enter(true, false, false) && enter(true, true, false));  // Enter が先: そのまま
    CHECK(!enter(false, true, false));
    CHECK(!enter(true, true, true) && !enter(true, false, false));  // Alt を先に離しても、Enter を離すまで隠す
    CHECK(!enter(false, false, false) && enter(true, false, false));  // 次の Enter は見える
    enter(false, false, false);
    CHECK(!enter(true, false, true) && !enter(true, false, false));  // 1 フレームより短い Alt: 知らせで分かる

    const LPARAM alt = LPARAM{1} << 29, repeat = LPARAM{1} << 30;
    CHECK(platform::IsAltEnter(WM_SYSKEYDOWN, VK_RETURN, alt) && !platform::IsAltEnter(WM_SYSKEYDOWN, VK_RETURN, alt | repeat));
    CHECK(!platform::IsAltEnter(WM_KEYDOWN, VK_RETURN, 0) && !platform::IsAltEnter(WM_SYSKEYDOWN, VK_F4, alt));
}
