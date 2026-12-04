#pragma once
// 最小のテスト用の仕組み: RM_TEST がケースを登録し、CHECK は失敗を記録して続ける。
// 失敗が 1 つでもあると exe は 0 以外を返すので、CI と tools/build.ps1 は終了コードに頼れる。

#include <filesystem>
#include <format>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace rmtest {

// このリポジトリの根 (tests/ の 1 つ上)。`fs::path(__FILE__)` と書かない: 狭い文字列から作ると、日本語の入った場所に
// 置いたリポジトリで読み違える (CLAUDE.md の「path を std::string から作らない」)。ここは幅広の文字列から作る。
inline std::filesystem::path RepoRoot() { return std::filesystem::path(L"" __FILE__).parent_path().parent_path(); }

// テストの一時フォルダ / ファイルの場所: %TEMP%\<name>_<このリポジトリの場所の印>。名前だけだと、worktree を並べて
// 同時にビルドしたとき、2 つの RMTests.exe が同じフォルダを消し合う。印は場所で決まるので、走らせるたびに増えない。
inline std::filesystem::path TempPath(std::wstring_view name) {
    const size_t mark = std::hash<std::wstring>{}(RepoRoot().native());
    return std::filesystem::temp_directory_path() / std::format(L"{}_{:08x}", name, static_cast<unsigned>(mark & 0xffffffffu));
}

struct Case {
    const char* name;
    void (*fn)();
};

std::vector<Case>& Registry();
void Fail(const char* file, int line, const char* expr);
void Count();

struct Registrar {
    Registrar(const char* name, void (*fn)()) { Registry().push_back({name, fn}); }
};

}  // namespace rmtest

#define RM_TEST(name)                                             \
    static void name();                                           \
    static ::rmtest::Registrar name##_registrar(#name, &name);    \
    static void name()

#define CHECK(expr)                                               \
    do {                                                          \
        ::rmtest::Count();                                        \
        if (!(expr)) ::rmtest::Fail(__FILE__, __LINE__, #expr);   \
    } while (0)
