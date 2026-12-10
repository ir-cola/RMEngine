#pragma once
// デバッグコンソールのサービス (Play の間とゲームの間だけ生きる: PlayServices.h)。docs/DEBUG_CONSOLE.md。
//
//   開く・閉じる   ゲームの設定の「デバッグコンソール ▸ 開くキー」(既定 `)。開いている間はキーボードがコンソールだけに届く
//                  (ScriptWorld::keyboardTaken。マウス・パッドはゲームへ。ゲームは止まらない: 止めるのは pause)
//   ログ           log::AddSink (どのスレッドからも) で全部を受け、フレームの初めに行にする
//   打つ           PlayFrame::typed (ホストが集めた文字とキー) と textInput (IME の窓の場所)
//   線             出している線 (lines) を毎フレーム、ホストの線の置き場へ (Commands.h)
//   スクリプト     rm::Console::Add で足したコマンド (ScriptConsole.cpp)。足したスクリプトが終わると一緒に消える
//                  (ScriptWorld::WatchScriptEnd)。中身は DLL の関数: ガード付きで呼び、後片付けも DLL の関数で

#include "rm_engine/debug_console/runtime/Commands.h"
#include "rm_engine/debug_console/runtime/Console.h"
#include "rm_engine/game_production/runtime/PlayServices.h"
#include "ui/TextEdit.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace rm::debug_console {

inline constexpr char kConsoleServiceName[] = "rm_engine.debug_console";

class ConsoleService final : public game_production::PlayService {
public:
    explicit ConsoleService(const game_production::PlayHost& host);
    ~ConsoleService() override;
    ConsoleService(const ConsoleService&) = delete;
    ConsoleService& operator=(const ConsoleService&) = delete;

    void Frame(const game_production::PlayFrame& f) override;

    // --- 描き手 (ConsoleDraw) が読むもの ---
    const Console& GetConsole() const { return console_; }
    bool IsOpen() const { return open_; }
    const ui::TextEdit& Edit() const { return edit_; }
    const std::wstring& Composition() const { return composition_; }  // IME で変換中の文字
    size_t Scroll() const { return scroll_; }  // 一番下から何行さかのぼって見ているか
    bool ShowFps() const { return state_.showFps; }
    float Fps() const { return fps_; }
    double Clock() const { return console_.Clock(); }

    // --- スクリプト (ScriptConsole.cpp) ---
    using RunFn = void (*)(void* user, uint32_t argc, const char* const* argv);
    using ReleaseFn = void (*)(void* user);
    // 今動いているスクリプト (world.currentScript) のコマンドを足す。足せない: false と *why (user はもう片付けてある)。
    bool AddScriptCommand(game_production::ScriptWorld& world, std::string_view name, std::string_view alias, std::string_view help,
                          RunFn run, void* user, ReleaseFn release, std::string* why);
    // スクリプトが足したコマンドを外す (はじめからあるものは外さない)。
    bool RemoveScriptCommand(std::string_view name);
    // コンソールに 1 行 (0: ふつう 1: 警告 2: エラー)。
    void Print(int level, std::string_view text);
    // 1 行を動かす (打った行として見せる。履歴には入れない)。知らないコマンド・深すぎる: false。
    bool RunLine(game_production::ScriptWorld& world, std::string_view line);

    // テスト用: 開く・閉じる (キーと同じ)。
    void SetOpen(bool open);

private:
    void Attach(game_production::ScriptWorld& world);
    void DrainLog();
    void Type(const ui::TypedText& typed, bool dropChars);
    void PressKey(const ui::KeyEvent& key);
    static void ScriptEnded(void* who, const void* script);

    game_production::PlayHost host_;
    Console console_;
    ConsoleState state_;
    ui::TextEdit edit_;
    std::wstring composition_;
    bool open_ = false;
    bool hinted_ = false;  // 最初に開いたときの 1 行を出した
    size_t scroll_ = 0;
    size_t pageRows_ = 10;
    double clock_ = 0;
    int runDepth_ = 0;  // コマンドの中から Run (rm::Console::Run) した深さ
    // FPS (実際の時間で 0.5 秒ごとに数え直す)
    float fps_ = 0;
    int fpsFrames_ = 0;
    double fpsTime_ = 0;
    // ログ (どのスレッドからも来る: ロックして溜め、フレームの初めに行にする)
    int sink_ = 0;
    std::mutex logLock_;
    std::vector<std::pair<int, std::string>> pending_;
};

}  // namespace rm::debug_console
