// スクリプトの API (RMConsole.h / RMConsoleAbi.h): コマンドを足す・外す・1 行出す・動かす。デバッグコンソールのサービスを通す。

#include "rm_engine/debug_console/runtime/ScriptConsole.h"

#include "rm_engine/debug_console/runtime/ConsoleService.h"
#include "rm_engine/debug_console/runtime/sdk/RMConsoleAbi.h"

#include <format>

namespace rm::debug_console {

namespace {

using game_production::ScriptWorld;

ScriptWorld& World(void* ctx) { return *static_cast<ScriptWorld*>(ctx); }

ConsoleService* Service(void* ctx) {
    ScriptWorld& w = World(ctx);
    return w.services ? dynamic_cast<ConsoleService*>(w.services->Find(kConsoleServiceName)) : nullptr;
}

const char* Text(const char* s) { return s ? s : ""; }

int Add(void* ctx, const char* name, const char* alias, const char* help, RmConsoleRun run, void* user, RmConsoleRelease release) {
    ScriptWorld& w = World(ctx);
    ConsoleService* s = Service(ctx);
    if (!s || !run) {
        if (release) game_production::CallScriptRelease(release, user);
        if (!s) w.TellOnce("console:none", "rm::Console::Add: デバッグコンソールが動いていません");
        return 0;
    }
    std::string why;
    if (s->AddScriptCommand(w, Text(name), Text(alias), Text(help), run, user, release, &why)) return 1;
    w.TellOnce(std::format("console:add:{}:{}", Text(name), why), std::format("rm::Console::Add: {}", why));
    return 0;
}

int Remove(void* ctx, const char* name) {
    ConsoleService* s = Service(ctx);
    return s && s->RemoveScriptCommand(Text(name)) ? 1 : 0;
}

void Print(void* ctx, int level, const char* text) {
    if (ConsoleService* s = Service(ctx)) s->Print(level, Text(text));
}

int Run(void* ctx, const char* line) {
    ConsoleService* s = Service(ctx);
    return s && s->RunLine(World(ctx), Text(line)) ? 1 : 0;
}

int IsOpen(void* ctx) {
    const ConsoleService* s = Service(ctx);
    return s && s->IsOpen() ? 1 : 0;
}

constexpr RmConsoleApi kTable{&Add, &Remove, &Print, &Run, &IsOpen};

}  // namespace

const game_production::ScriptApiPart& ScriptConsolePart() {
    static const game_production::ScriptApiPart part{RM_PART_CONSOLE, RM_PART_CONSOLE_VERSION, &kTable};
    return part;
}

}  // namespace rm::debug_console
