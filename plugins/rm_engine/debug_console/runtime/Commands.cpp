#include "rm_engine/debug_console/runtime/Commands.h"

#include "rm_engine/game_production/runtime/Globals.h"
#include "rm_engine/game_production/runtime/Scene.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <charconv>
#include <cmath>
#include <format>
#include <optional>

namespace rm::debug_console {

namespace {

using game_production::ScriptWorld;

std::optional<float> ParseFloat(std::string_view text) {
    float v = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (ec != std::errc() || end != text.data() + text.size() || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::optional<int> ParseInt(std::string_view text) {
    int v = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (ec != std::errc() || end != text.data() + text.size()) return std::nullopt;
    return v;
}

// ゲームが動いていない (最初のフレームの前・テストで渡していない): 答えて false。
bool Running(Console& c, const ConsoleState& s) {
    if (s.world) return true;
    c.Fail("ゲームが動いていません");
    return false;
}

std::string Scale(float v) { return std::format("{:g}", v); }

// on / off / 無し (切り替え) を読む。読めない: Fail して nullopt。
std::optional<bool> Switch(Console& c, std::span<const std::string> args, bool now) {
    if (args.empty()) return !now;
    if (const auto v = ParseOnOff(args[0])) return *v;
    c.Fail(std::format("「{}」は on か off で (何も書かなければ切り替え)", args[0]));
    return std::nullopt;
}

void Help(Console& c, std::span<const std::string> args) {
    if (!args.empty()) {
        const Command* cmd = c.Find(args[0]);
        if (!cmd) {
            c.Fail(std::format("「{}」というコマンドはありません", args[0]));
            return;
        }
        c.Reply(cmd->alias.empty() ? std::format("{}: {}", cmd->name, cmd->help)
                                   : std::format("{} ({}): {}", cmd->name, cmd->alias, cmd->help));
        return;
    }
    c.Reply("コマンド (英字の名前か日本語の別名で。語は空白で分け、空白を含む語は \"…\" で):");
    for (const Command& cmd : c.Commands()) {
        c.Reply(cmd.alias.empty() ? std::format("  {} - {}", cmd.name, cmd.help) : std::format("  {} ({}) - {}", cmd.name, cmd.alias, cmd.help));
    }
    c.Reply("Tab: 補う  ↑ ↓: 前に打った行  PageUp / PageDown: 前の行を見る  Esc: 消す・閉じる");
}

void TimeScale(Console& c, ConsoleState& s, std::span<const std::string> args) {
    if (!Running(c, s)) return;
    ScriptWorld& w = *s.world;
    if (args.empty()) {
        c.Reply(std::format("時間の倍率: {}", Scale(w.timeScale)));
        return;
    }
    const auto v = ParseFloat(args[0]);
    if (!v) {
        c.Fail(std::format("「{}」は数ではありません (例: timescale 0.5)", args[0]));
        return;
    }
    w.timeScale = game_production::ClampTimeScale(*v);
    c.Reply(std::format("時間の倍率を {} にしました", Scale(w.timeScale)));
}

void Pause(Console& c, ConsoleState& s) {
    if (!Running(c, s)) return;
    ScriptWorld& w = *s.world;
    if (w.timeScale > 0) {
        s.scaleBeforePause = w.timeScale;
        w.timeScale = 0;
        c.Reply("止めました (時間の倍率 0。もう一度 pause で動かす)");
    } else {
        w.timeScale = s.scaleBeforePause > 0 ? s.scaleBeforePause : 1;
        c.Reply(std::format("動かしました (時間の倍率 {})", Scale(w.timeScale)));
    }
}

void SceneCmd(Console& c, ConsoleState& s, std::span<const std::string> args) {
    if (!Running(c, s)) return;
    ScriptWorld& w = *s.world;
    if (w.sceneNames.empty()) {
        c.Fail("ゲームのシーンの一覧がありません");
        return;
    }
    if (args.empty()) {
        c.Reply("シーン (scene 番号 か scene 名前 で切り替え):");
        for (size_t i = 0; i < w.sceneNames.size(); ++i) {
            c.Reply(std::format("  {} {}{}", i + 1, w.sceneNames[i], static_cast<int>(i) == w.sceneIndex ? "  (今)" : ""));
        }
        return;
    }
    const std::string want = JoinArgs(args);
    int index = -1;
    if (const auto n = ParseInt(want); n && *n >= 1 && *n <= static_cast<int>(w.sceneNames.size())) index = *n - 1;
    for (size_t i = 0; index < 0 && i < w.sceneNames.size(); ++i) {
        if (w.sceneNames[i] == want) index = static_cast<int>(i);
    }
    if (index < 0) {
        c.Fail(std::format("「{}」というシーンはありません (scene で一覧)", want));
        return;
    }
    if (!game_production::AskScene(w, index, nullptr)) {
        c.Fail("今はシーンを切り替えられません (切り替えの途中)");
        return;
    }
    c.Reply(std::format("シーン {} に切り替えます", w.sceneNames[static_cast<size_t>(index)]));
}

void Global(Console& c, ConsoleState& s, std::span<const std::string> args) {
    if (!Running(c, s)) return;
    game_production::GlobalStore& store = s.world->globals;
    if (args.empty()) {
        if (store.Size() == 0) {
            c.Reply("グローバル変数はありません (ゲームの設定の グローバル変数 で作る)");
            return;
        }
        for (const auto& [name, value] : store.Values()) c.Reply(std::format("  {} = {}", name, game_production::FormatGlobalValue(value)));
        return;
    }
    game_production::GlobalValue* g = store.Find(args[0]);
    if (!g) {
        c.Fail(std::format("「{}」というグローバル変数はありません (global で一覧)", args[0]));
        return;
    }
    if (args.size() == 1) {
        c.Reply(std::format("{} = {}", args[0], game_production::FormatGlobalValue(*g)));
        return;
    }
    const std::string text = JoinArgs(args.subspan(1));
    const auto v = game_production::ParseGlobalValue(g->type, text);
    if (!v) {
        c.Fail(std::format("「{}」は {} の値になりません (今: {})", text, args[0], game_production::FormatGlobalValue(*g)));
        return;
    }
    *g = *v;
    c.Reply(std::format("{} = {}", args[0], game_production::FormatGlobalValue(*g)));
}

void ScriptLines(Console& c, ConsoleState& s, std::optional<bool> on) {
    if (!Running(c, s)) return;
    ScriptWorld& w = *s.world;
    if (w.debug && !s.scriptLines) {
        c.Reply("エディターの Play では、スクリプトの線 (rm::Debug) はいつも出ています");
        return;
    }
    if (!w.hostLines) {
        c.Fail("このゲームは線を描けません");
        return;
    }
    const bool want = on.value_or(!s.scriptLines);
    s.scriptLines = want;
    w.debug = want ? w.hostLines : nullptr;
    c.Reply(want ? "スクリプトの線 (rm::Debug) を出しました" : "スクリプトの線 (rm::Debug) を消しました");
}

void SetLines(Console& c, LinesSwitch& l, bool on) {
    l.on = on;
    c.Reply(std::format("{}の線を{}", l.label, on ? "出しました" : "消しました"));
}

void Lines(Console& c, ConsoleState& s, std::span<const std::string> args) {
    if (args.empty()) {
        c.Reply("線 (lines 名前 on / off。何も書かなければ切り替え):");
        for (const LinesSwitch& l : s.lines) c.Reply(std::format("  {} ({}) {}", l.name, l.label, l.on ? "on" : "off"));
        c.Reply(std::format("  script (スクリプトの rm::Debug) {}", s.scriptLines || (s.world && s.world->debug) ? "on" : "off"));
        return;
    }
    std::optional<bool> on;
    if (args.size() > 1) {
        on = ParseOnOff(args[1]);
        if (!on) {
            c.Fail(std::format("「{}」は on か off で", args[1]));
            return;
        }
    }
    if (args[0] == "script" || args[0] == "スクリプト") {
        ScriptLines(c, s, on);
        return;
    }
    for (LinesSwitch& l : s.lines) {
        if (args[0] == l.name || args[0] == l.label) {
            SetLines(c, l, on.value_or(!l.on));
            return;
        }
    }
    c.Fail(std::format("「{}」という線はありません (lines で一覧)", args[0]));
}

void Fps(Console& c, ConsoleState& s, std::span<const std::string> args) {
    const auto on = Switch(c, args, s.showFps);
    if (!on) return;
    s.showFps = *on;
    c.Reply(s.showFps ? "FPS を右上に出しました" : "FPS を消しました");
}

void Filter(Console& c, std::span<const std::string> args) {
    LogFilter level = LogFilter::All;
    size_t from = 0;
    if (!args.empty()) {
        const std::string& w = args[0];
        if (w == "all" || w == "全部") {
            from = 1;
        } else if (w == "warn" || w == "警告") {
            level = LogFilter::Warn;
            from = 1;
        } else if (w == "error" || w == "エラー") {
            level = LogFilter::Error;
            from = 1;
        }
    }
    std::string text = JoinArgs(args.subspan(from));
    const char* what = level == LogFilter::Error ? "エラー" : level == LogFilter::Warn ? "警告とエラー" : "全部";
    c.Reply(text.empty() ? std::format("ログ: {}", what) : std::format("ログ: {} のうち「{}」を含む行", what, text));
    c.SetFilter(level, std::move(text));
}

}  // namespace

void AddBuiltins(Console& console, ConsoleState& state) {
    ConsoleState* s = &state;
    const auto add = [&](const char* name, const char* alias, const char* help, CommandFn run) {
        console.Add({.name = name, .alias = alias, .help = help, .run = std::move(run)});
    };
    add("help", "ヘルプ", "コマンドの一覧。help 名前: そのコマンドの説明", [](Console& c, std::span<const std::string> a) { Help(c, a); });
    add("clear", "消す", "コンソールの行を全部消す", [](Console& c, std::span<const std::string>) { c.Clear(); });
    add("timescale", "時間", "時間の倍率を見る。timescale 0.5: ゆっくり (0〜100)",
        [s](Console& c, std::span<const std::string> a) { TimeScale(c, *s, a); });
    add("pause", "一時停止", "時間を止める (倍率 0)。もう一度で前の倍率に戻す", [s](Console& c, std::span<const std::string>) { Pause(c, *s); });
    add("scene", "シーン", "シーンの一覧。scene 番号 / scene 名前: 切り替える",
        [s](Console& c, std::span<const std::string> a) { SceneCmd(c, *s, a); });
    add("global", "変数", "グローバル変数の一覧。global 名前: 見る。global 名前 値: 決める",
        [s](Console& c, std::span<const std::string> a) { Global(c, *s, a); });
    add("lines", "線", "線の一覧。lines 名前 on / off: 出す・消す (physics: 当たりの形、script: rm::Debug)",
        [s](Console& c, std::span<const std::string> a) { Lines(c, *s, a); });
    add("fps", "FPS", "FPS を右上に出す・消す (on / off。何も書かなければ切り替え)", [s](Console& c, std::span<const std::string> a) { Fps(c, *s, a); });
    add("filter", "絞る", "ログを絞る: filter warn / error / all と、含む文字 (filter error enemy)。filter だけ: 全部",
        [](Console& c, std::span<const std::string> a) { Filter(c, a); });
    for (size_t i = 0; i < state.lines.size(); ++i) {
        const LinesSwitch& l = state.lines[i];
        add((l.name + ".lines").c_str(), (l.label + "の線").c_str(), (l.label + "の線を出す・消す (on / off。何も書かなければ切り替え)").c_str(),
            [s, i](Console& c, std::span<const std::string> a) {
                LinesSwitch& sw = s->lines[i];
                if (const auto on = Switch(c, a, sw.on)) SetLines(c, sw, *on);
            });
    }
}

void DrawSwitchedLines(const ConsoleState& state, const game_production::Scene& scene) {
    if (!state.world || !state.world->hostLines) return;
    for (const LinesSwitch& l : state.lines) {
        if (l.on && l.lines) l.lines(scene, *state.world->hostLines);
    }
}

}  // namespace rm::debug_console
