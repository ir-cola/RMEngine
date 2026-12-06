#pragma once
// 落ちた場所を知る (docs/DEBUGGING.md 1-5)。
//
//   CaptureCrash      例外の場で呼ぶ (__except のフィルターの中)。何が起きたかと呼び出しの列を写し
//                     取るだけ: メモリを確保せず、スタックもほとんど使わない (スタックあふれでも使える)
//   SymbolizeStack    写した列を、後で「関数・ファイル・行」にする (DbgHelp。PDB があれば)
//   InstallCrashHandler  捕まえられなかった例外・terminate・abort で、ミニダンプと文章を書く
//
// ランタイム: エディターも書き出したゲームも使う。

#include "platform/Win.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace rm::platform {

struct CrashStack {
    static constexpr int kMax = 40;
    uint64_t address[kMax] = {};  // 0 番は落ちた命令。それより後は戻り先
    int count = 0;
};

struct CrashInfo {
    unsigned long code = 0;  // 例外コード (0: 何も無い)
    int access = -1;         // アクセス違反: 0 読み込み、1 書き込み、8 実行。ほかは -1
    uint64_t target = 0;     // アクセス違反の相手のアドレス
    char what[256] = {};     // C++ の例外が std::exception の仲間なら、その what()
    CrashStack stack;
};

// 例外のコードと記録から `out` を埋める。__except のフィルターか、未処理例外のフィルターから呼ぶ。
void CaptureCrash(const EXCEPTION_POINTERS* p, CrashInfo& out);
// 何が起きたか (日本語の 1 文。末尾の句点なし)。
std::string DescribeCrash(const CrashInfo& info);

struct StackFrameText {
    std::string module;    // "Scripts_0007.dll"
    std::string function;  // 分からなければ空
    std::string file;      // ソースのフルパス。分からなければ空
    int line = 0;
    uint64_t offset = 0;  // モジュールの先頭から
};
// 呼び出しの列を名前にする。ほかのスレッドと重ねて呼んでもよい (中で 1 つずつ)。
std::vector<StackFrameText> SymbolizeStack(const CrashStack& stack);
// "Mover.cpp(23) Mover::Tick"。ソースが分からなければ "Scripts.dll+0x1A2B" (+ 関数名)。
std::string FrameText(const StackFrameText& frame);

struct CrashHandlerOptions {
    std::filesystem::path folder;  // レポートとミニダンプを書く所
    std::wstring product;          // ファイルの中と知らせの窓の名前
    // 知らせの窓の文 ({} はレポートのパス)。空なら窓を出さない (テストや書き出しの確認)。
    std::wstring dialog;
};
// このプロセスで 1 回だけ呼ぶ (呼んだスレッドの、スタックあふれの時の余りも取っておく)。
void InstallCrashHandler(const CrashHandlerOptions& options);
// 知らせの窓の文を入れ替える (言語を変えた)。
void SetCrashDialogText(std::wstring dialog);

// `folder` に文章のレポート (.txt) とミニダンプ (.dmp) を書く。書いた .txt のパス (失敗: 空)。
// `p`: 例外の場 (null: ミニダンプに例外の情報を入れない)。`thread`: 落ちたスレッド (0: 呼んだスレッド)。
std::filesystem::path WriteCrashReport(const std::filesystem::path& folder, const std::wstring& product, const CrashInfo& info,
                                       EXCEPTION_POINTERS* p, DWORD thread = 0);
// 前に落ちた時のレポート (ハンドラーが "last_crash.txt" に書いた物)。読むと消す。無ければ空。
std::filesystem::path TakeLastCrashReport(const std::filesystem::path& folder);

}  // namespace rm::platform
