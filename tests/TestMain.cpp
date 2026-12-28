#include "Test.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _DEBUG
#include <crtdbg.h>
#endif

namespace rmtest {

namespace {
int g_checks = 0;
int g_failures = 0;
const char* g_current = "";
}  // namespace

std::vector<Case>& Registry() {
    static std::vector<Case> cases;
    return cases;
}

void Count() { ++g_checks; }

void Fail(const char* file, int line, const char* expr) {
    ++g_failures;
    std::printf("  FAIL [%s] %s(%d): %s\n", g_current, file, line, expr);
}

}  // namespace rmtest

// RMTests.exe [名前の一部]: その文字を名前に含むテストだけを走らせる (tools/check_vs_debug.ps1 など)。
// RMTests.exe --part 2/6: 全部を 6 つに分けた 2 番目だけ (6 つを同時に走らせると早く終わる。一時フォルダーはプロセスごと)。
int main(int argc, char** argv) {
    using namespace rmtest;
    const char* only = argc > 1 ? argv[1] : nullptr;
    int part = 1, parts = 1;
    if (only && std::strcmp(only, "--part") == 0) {
        if (argc < 3 || sscanf_s(argv[2], "%d/%d", &part, &parts) != 2 || part < 1 || part > parts) {
            std::printf("usage: RMTests.exe --part 1/6\n");
            return 2;
        }
        only = nullptr;
    }
    size_t ran = 0, index = 0;
    _putenv_s("RM_BENCH_MUTE", "1");  // (音の装置を開くテストがあっても、音は出さない)
#ifdef _DEBUG
    // Debug の CRT の確認 (範囲外の添字など) は、窓を出さずに文を標準エラーに書く (2026-11-26: 画面の無い所で
    // 走らせると、何で止まったか分からないまま落ちていた)。
    for (const int kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
    }
#endif
    for (const auto& c : Registry()) {
        if (only && !std::strstr(c.name, only)) continue;
        if (index++ % static_cast<size_t>(parts) != static_cast<size_t>(part - 1)) continue;
        ++ran;
        g_current = c.name;
        const int before = g_failures;
        c.fn();
        std::printf("%-40s %s\n", c.name, g_failures == before ? "ok" : "FAILED");
        std::fflush(stdout);  // (途中で落ちたとき、最後に出た行が本当に最後に終わったテスト)
    }
    std::printf("\n%zu tests, %d checks, %d failures\n", ran, g_checks, g_failures);
    // 名前で絞ったのに 1 つも合わなかった: 何も確かめていないので成功にしない (2026-12-04: テストの名前を変えたり
    // RM_VS_ONLY を打ち間違えたりすると、tools/check_vs_debug.ps1 が何も走らせずに成功になっていた)。
    if (only && ran == 0) {
        std::printf("no test has \"%s\" in its name\n", only);
        return 2;
    }
    return g_failures == 0 ? 0 : 1;
}
