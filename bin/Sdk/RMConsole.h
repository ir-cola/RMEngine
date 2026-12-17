// RMConsole.h - スクリプトからデバッグコンソールにコマンドを足す (プラグイン デバッグコンソール が提供する。docs/DEBUG_CONSOLE.md)。
//
//   #include "RMConsole.h"
//   void BeginPlay(rm::Entity self) {
//       rm::Console::Add("heal", "回復", "HP を満たす。heal 数: その分だけ", [this](const rm::Console::Args& args) {
//           hp = args.empty() ? maxHp : std::atoi(args[0].c_str());
//           rm::Console::Print("HP: " + std::to_string(hp));
//       });
//   }
//   rm::Console::Run("timescale 0.5");   // 打ったのと同じ
//   rm::Console::IsOpen();               // 開いている (キーボードはコンソールのもの)
//
// 足したコマンドは、足したスクリプトが終わる (EndPlay・エンティティと一緒に消える) と一緒に消える。
// 書き出しで「デバッグコンソールを入れる」をオフにしたゲームでは、どの関数も何もしない (Add は false)。
#pragma once

#include "RM.h"
#include "RMConsoleAbi.h"

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rm {
namespace Console {

using Args = std::vector<std::string>;  // コマンドの名前の後ろの語 (空白で分けたもの。"…" は 1 つ)
using Fn = std::function<void(const Args& args)>;

namespace detail {
inline const RmConsoleApi* Get() {
    static const RmConsoleApi* api = Part<RmConsoleApi>(RM_PART_CONSOLE, RM_PART_CONSOLE_VERSION);  // エンジンのもの、ずっと
    return api;
}
inline void Run(void* user, uint32_t argc, const char* const* argv) {
    Args args;
    args.reserve(argc);
    for (uint32_t i = 0; i < argc; ++i) args.emplace_back(argv[i] ? argv[i] : "");
    (*static_cast<Fn*>(user))(args);
}
inline void Release(void* user) { delete static_cast<Fn*>(user); }
}  // namespace detail

// コマンドを足す。`alias`: 日本語の別名 (空: なし)。足せない (名前が使えない・もうある・コンソールが無い): false。
inline bool Add(std::string_view name, std::string_view alias, std::string_view help, Fn fn) {
    const RmConsoleApi* c = detail::Get();
    if (!c || !fn) return false;
    const std::string n(name), a(alias), h(help);
    return c->add(Api()->ctx, n.c_str(), a.c_str(), h.c_str(), &detail::Run, new Fn(std::move(fn)), &detail::Release) != 0;
}
inline bool Add(std::string_view name, std::string_view help, Fn fn) { return Add(name, std::string_view(), help, std::move(fn)); }
inline bool Remove(std::string_view name) {
    const RmConsoleApi* c = detail::Get();
    const std::string n(name);
    return c && c->remove(Api()->ctx, n.c_str()) != 0;
}
// コンソールに 1 行 (ログ・game.log には書かない: 残したいときは rm::Log)。
inline void Print(std::string_view text) {
    const std::string t(text);
    if (const RmConsoleApi* c = detail::Get()) c->print(Api()->ctx, 0, t.c_str());
}
inline void PrintWarn(std::string_view text) {
    const std::string t(text);
    if (const RmConsoleApi* c = detail::Get()) c->print(Api()->ctx, 1, t.c_str());
}
inline void PrintError(std::string_view text) {
    const std::string t(text);
    if (const RmConsoleApi* c = detail::Get()) c->print(Api()->ctx, 2, t.c_str());
}
// 打ったのと同じように 1 行を動かす。そのコマンドが無い: false。
inline bool Run(std::string_view line) {
    const RmConsoleApi* c = detail::Get();
    const std::string l(line);
    return c && c->run(Api()->ctx, l.c_str()) != 0;
}
inline bool IsOpen() {
    const RmConsoleApi* c = detail::Get();
    return c && c->isOpen(Api()->ctx) != 0;
}

}  // namespace Console
}  // namespace rm
