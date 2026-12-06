#pragma once
// Visual Studio 2022 を、このエディター (かゲーム) のプロセスにつなぐ / 外す (docs/DEBUGGING.md 1-1)。
//
//   1. Running Object Table から、`solution` を開いている Visual Studio (VisualStudio.DTE.17.0) を探す
//   2. 無ければ devenv.exe でソリューションを開いて、現れるまで待つ
//   3. その DTE の Debugger.LocalProcesses から自分のプロセスを探して Attach
//
// どれも待つ (秒から分)。ワーカースレッド (editor/app/Worker) で呼ぶこと。COM はこの中で始めて終える。

#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>

namespace rm::game_production {

struct VsResult {
    bool ok = false;
    std::string message;  // コンソール用の 1 行 (日本語)
};

// `progress`: 途中の知らせ (「Visual Studio を起動しています」など。日本語)。このスレッドで呼ぶ。
VsResult AttachVisualStudio(const std::filesystem::path& solution, unsigned long pid, std::stop_token stop,
                            const std::function<void(std::string)>& progress);
// 開いている Visual Studio のどれかが `pid` につながっていれば外す (プログラムは動き続ける)。
VsResult DetachVisualStudio(unsigned long pid, std::stop_token stop);

// Visual Studio 2022 の devenv.exe (vswhere)。無ければ空。
std::filesystem::path FindDevenv();
// 2 つのパスが同じファイルを指すか (大文字小文字と区切りの違いを無視。純粋: テストする)。
bool SameFilePath(const std::filesystem::path& a, const std::filesystem::path& b);
// Running Object Table の名前が Visual Studio 2022 のものか ("!VisualStudio.DTE.17.0:<プロセス番号>")。
// そのプロセス番号 (違えば 0)。純粋: テストする。
unsigned long VsProcessOfMoniker(const std::wstring& displayName);

}  // namespace rm::game_production
