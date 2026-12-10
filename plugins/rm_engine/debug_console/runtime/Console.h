#pragma once
// デバッグコンソールの核 (純粋: 描かない・ファイルも窓も知らない。tests/TestDebugConsole.cpp)。docs/DEBUG_CONSOLE.md。
//
//   行          Print            ログ (情報・警告・エラー) と、打った行・コマンドの答え。古いものから捨てる (kMaxLines)
//   コマンド    Add / Remove     英字の名前 (大文字小文字は同じ) と日本語の別名。足したスクリプト (owner) ごとに外せる
//   打つ        Submit           行を分け (SplitArgs: 空白で、"…" は 1 つ)、最初の語のコマンドを呼ぶ。履歴に残す
//   履歴        HistoryBack / Forward (↑ ↓)
//   補う        Complete (Tab)   最初の語を、名前と別名から
//   絞る        SetFilter        ログの行だけ (レベルと文字)。打った行と答えはいつも見せる

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rm::debug_console {

enum class LineKind : uint8_t {
    Info,   // ログ: 情報
    Warn,   // ログ: 警告
    Error,  // ログ: エラー
    Input,  // 打った行 ("> timescale 0.5")
    Reply,  // コマンドの答え
    Fail,   // コマンドの答え (うまくいかなかった)
};

struct ConsoleLine {
    LineKind kind = LineKind::Info;
    std::string text;  // UTF-8、1 行 (改行を含まない)
    double time = 0;   // 足したときのコンソールの時計 (閉じているとき、新しい行だけを少しの間見せる)
};

class Console;
// コマンドの中身。`args`: コマンドの名前の後ろの語 (SplitArgs で分けたもの)。答えは console.Reply / Fail で。
using CommandFn = std::function<void(Console& console, std::span<const std::string> args)>;

struct Command {
    std::string name;   // 英字・数字・. _ - (IsCommandName)。大文字小文字を区別しない
    std::string alias;  // 日本語の別名 (空: なし。空白を含まない)
    std::string help;   // 1 行の説明 (help に出す)
    CommandFn run;
    const void* owner = nullptr;  // 足したスクリプト (null: コンソールとプラグインのもの)
};

enum class LogFilter : uint8_t { All, Warn, Error };  // Warn: 警告とエラー

// 1 行を語に分ける: 空白 (スペース・タブ) で区切り、"…" の中は空白も 1 つの語 (\" と \\ はその文字)。閉じない " は行の終わりまで。
std::vector<std::string> SplitArgs(std::string_view line);
// コマンドの名前に使えるか: 1〜64 文字の ASCII の英字・数字・. _ - (最初は英字)。
bool IsCommandName(std::string_view name);
// on / off の語 (on off オン オフ 1 0 true false。大文字小文字は同じ)。それ以外: nullopt。
std::optional<bool> ParseOnOff(std::string_view word);
// `args` を空白 1 つでつなぐ (global の値: "1, 2, 3" は分かれて届く)。
std::string JoinArgs(std::span<const std::string> args);

class Console {
public:
    static constexpr size_t kMaxLines = 1000;
    static constexpr size_t kMaxHistory = 100;

    // 時計 (秒。行の time になる)。サービスが毎フレーム進める。
    void SetClock(double seconds) { clock_ = seconds; }
    double Clock() const { return clock_; }

    // 行を足す (改行で分けて、1 行ずつ。\r は捨てる)。
    void Print(LineKind kind, std::string_view text);
    void Reply(std::string_view text) { Print(LineKind::Reply, text); }
    void Fail(std::string_view text) { Print(LineKind::Fail, text); }
    void Clear() { lines_.clear(); }
    const std::deque<ConsoleLine>& Lines() const { return lines_; }

    // コマンドを足す。名前が使えない・名前か別名がもうある: false と *why (日本語)。
    bool Add(Command command, std::string* why = nullptr);
    // 名前 (または別名) のコマンドを外す。無い: false。
    bool Remove(std::string_view word);
    // `owner` が足したコマンドを全部外す (null: スクリプトが足したもの全部)。外した数。
    size_t RemoveOwnedBy(const void* owner);
    // 名前 (大文字小文字は同じ) か別名で。無い: null。
    const Command* Find(std::string_view word) const;
    const std::vector<Command>& Commands() const { return commands_; }

    // 打った 1 行: 打った行として見せ、履歴に足し、動かす (Run)。空の行: 何もしない (false)。
    bool Submit(std::string_view line);
    // 1 行を動かす (スクリプトの rm::Console::Run も)。echo: 打った行として見せる。知らないコマンド: Fail の行と false。
    bool Run(std::string_view line, bool echo);

    // ↑: 1 つ前の打った行 (最初の ↑ で今打っている途中の行を覚える)。もう無い: nullopt。
    std::optional<std::string> HistoryBack(std::string_view current);
    // ↓: 1 つ後の行 (一番後の次は、覚えておいた途中の行)。↑ をしていない: nullopt。
    std::optional<std::string> HistoryForward();
    const std::vector<std::string>& History() const { return history_; }

    // Tab: 最初の語 (空白の前) を、名前と別名から補う。1 つなら名前と空白、いくつもあれば共通の所まで補い、候補を Reply の行で見せる。
    // 補えない (空白の後・候補が無い): そのまま。
    std::string Complete(std::string_view text);

    void SetFilter(LogFilter level, std::string text);
    LogFilter FilterLevel() const { return filter_; }
    const std::string& FilterText() const { return filterText_; }
    // 絞り込みで見せる行か (打った行と答えはいつも)。
    bool Shown(const ConsoleLine& line) const;

private:
    std::deque<ConsoleLine> lines_;
    std::vector<Command> commands_;
    std::vector<std::string> history_;
    size_t historyAt_ = 0;     // ↑ ↓ で見ている所 (history_.size(): 打っている途中の行)
    bool browsing_ = false;
    std::string draft_;        // ↑ を始めたときに打っていた行
    LogFilter filter_ = LogFilter::All;
    std::string filterText_;
    double clock_ = 0;
};

}  // namespace rm::debug_console
