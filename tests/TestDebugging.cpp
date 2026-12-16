// デバッグの道具 (docs/DEBUGGING.md): 落ちた場所の記録 (platform/Crash)、Play の進め方 (core/FrameStep)、
// Visual Studio を探すときの比べ方 (VsDebugger。本物の Visual Studio につなぐのは画面の確認で)、
// 本物の MSBuild で最適化なしに作ったスクリプトが落ちたら、ソースの行が分かること。

#include "Test.h"

#include "base/Utf.h"
#include "core/FrameStep.h"
#include "platform/Crash.h"
#include "rm_engine/game_production/editor/ScriptBuild.h"
#include "rm_engine/game_production/editor/VsDebugger.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace rm;
using namespace rm::game_production;
namespace fs = std::filesystem;

namespace {

fs::path Repo() { return rmtest::RepoRoot(); }

fs::path ExeFolder() {
    wchar_t buf[MAX_PATH];
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return fs::path(buf).parent_path();
}

platform::CrashInfo g_info;

int Keep(EXCEPTION_POINTERS* p) {
    platform::CaptureCrash(p, g_info);
    return EXCEPTION_EXECUTE_HANDLER;
}

__declspec(noinline) void WriteNull(volatile int* p) { *p = 1; }

void Catch(void (*crash)()) {
    __try {
        crash();
    } __except (Keep(GetExceptionInformation())) {
    }
}

void CrashWriteNull() { WriteNull(nullptr); }
void CrashThrow() { throw std::out_of_range("index 7 is out of range"); }

std::string ReadText(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

}  // namespace

RM_TEST(Debugging_PlayStep) {
    CHECK(PlayStep(1.0 / 60, false, 60) == 1.0 / 60);
    CHECK(PlayStep(2.0, false, 60) == 0.25);  // 長いコマは 0.25 秒まで
    CHECK(PlayStep(2.0, true, 50) == 1.0 / 50);  // デバッガーで止まっていた: 1 コマ分
    CHECK(PlayStep(0.3, true, 60) == 0.25);  // 0.5 秒までは普通の長いコマ
    CHECK(PlayStep(-1, true, 60) == 0 && PlayStep(0, false, 60) == 0);
}

// フレームの刻み: 待ちが毎回 0.4 ms 長くても、遅れはたまらない (1 秒に 60 のまま)。
RM_TEST(Debugging_NextFrameDue) {
    const double period = 1.0 / 60;
    double due = 0, now = 0;
    for (int i = 0; i < 600; ++i) {
        due = NextFrameDue(due, now + 0.003, period);  // (0.003: そのフレームの仕事)
        now = due + 0.0004;
    }
    CHECK(std::abs(now - 10.0004) < 1e-6);
    CHECK(NextFrameDue(1, 1.5, period) == 1.5);                                    // 大きく遅れた: 今から刻み直す
    CHECK(std::abs(NextFrameDue(1, 1.02, period) - (1 + period)) < 1e-12);  // 少しの遅れ: 次で取り戻す
}

RM_TEST(Debugging_CrashInfo_AccessViolationAndThrow) {
    Catch(&CrashWriteNull);
    CHECK(g_info.code == EXCEPTION_ACCESS_VIOLATION && g_info.access == 1 && g_info.target == 0);
    CHECK(platform::DescribeCrash(g_info).find("null") != std::string::npos);
    const auto frames = platform::SymbolizeStack(g_info.stack);
    CHECK(!frames.empty());
    bool found = false;
    for (const auto& f : frames) {
        if (f.function.find("WriteNull") != std::string::npos && f.file.find("TestDebugging.cpp") != std::string::npos && f.line > 0) found = true;
    }
    CHECK(found);  // (RMTests の PDB から、落ちた行まで分かる)

    Catch(&CrashThrow);
    CHECK(std::string(g_info.what) == "index 7 is out of range");
    CHECK(platform::DescribeCrash(g_info).find("index 7 is out of range") != std::string::npos);
}

RM_TEST(Debugging_CrashReport_Writes) {
    const fs::path folder = fs::temp_directory_path() / (L"rm_crash_test_" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(folder, ec);
    Catch(&CrashWriteNull);
    const fs::path report = platform::WriteCrashReport(folder, L"Test", g_info, nullptr);
    CHECK(!report.empty() && fs::exists(report, ec));
    const std::string text = ReadText(report);
    CHECK(text.find("WriteNull") != std::string::npos);
    fs::path dump = report;
    CHECK(fs::file_size(dump.replace_extension(L".dmp"), ec) > 0);
    CHECK(platform::TakeLastCrashReport(folder).empty());  // (last_crash.txt はハンドラーだけが書く)
    {
        std::ofstream(folder / L"last_crash.txt", std::ios::binary) << PathToUtf8(report);
    }
    CHECK(platform::TakeLastCrashReport(folder) == report);
    CHECK(platform::TakeLastCrashReport(folder).empty());
    fs::remove_all(folder, ec);
}

RM_TEST(Debugging_VisualStudioNames) {
    CHECK(VsProcessOfMoniker(L"!VisualStudio.DTE.17.0:1234") == 1234);
    CHECK(VsProcessOfMoniker(L"!VisualStudio.DTE.16.0:1234") == 0);
    CHECK(VsProcessOfMoniker(L"!VisualStudio.DTE.17.0:12x") == 0);
    CHECK(VsProcessOfMoniker(L"!VisualStudio.DTE.17.0:") == 0);
    CHECK(SameFilePath(L"C:\\Games\\My\\Scripts.sln", L"c:/games/my/./Scripts.sln"));
    CHECK(!SameFilePath(L"C:\\Games\\My\\Scripts.sln", L"C:\\Games\\Other\\Scripts.sln"));
    CHECK(!SameFilePath(L"", L""));
}

RM_TEST(Debugging_ScriptProject_DebugSettings) {
    ScriptBuildRequest r;
    r.project = L"C:/Games/My & Game";
    r.engine = L"C:/RM";
    r.projectFile = L"C:/Games/My & Game/My & Game.rmpf";
    const std::string v = ScriptVcxproj(r);
    CHECK(v.find("<LocalDebuggerCommand>$(RmEngineDir)RM_Engine.exe</LocalDebuggerCommand>") != std::string::npos);
    CHECK(v.find("--project \"$(MSBuildThisFileDirectory)..\\..\\My &amp; Game.rmpf\"") != std::string::npos);
    CHECK(v.find("<Optimization>Disabled</Optimization>") != std::string::npos);
    CHECK(v.find("/PDBALTPATH:%25_PDB%25") != std::string::npos);
}

// 本物の MSBuild: デバッグ用 (最適化なし) に作り、null へ書くスクリプトと C++ の例外を投げるスクリプトを
// 動かす。どちらもそのスクリプトだけが止まり、知らせにソースの行が入る。書き出し用のデバッグ情報も確かめる。
RM_TEST(Debugging_RealMSBuild_CrashSaysTheLine) {
    if (FindMSBuild().empty()) {
        std::printf("    (Visual Studio 2022 が無いので、本物のビルドは飛ばしました)\n");
        return;
    }
    const fs::path project = fs::temp_directory_path() / (L"rm_debug_test_" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(project, ec);
    fs::create_directories(ScriptsFolder(project), ec);
    {
        std::ofstream h(ScriptsFolder(project) / L"Breaker.h", std::ios::binary);
        h << "#pragma once\n#include \"RM.h\"\nRM_SCRIPT()\nstruct Breaker {\n    RM_PROPERTY() int how = 0;\n    void Tick(rm::Entity self, float dt);\n};\n";
        std::ofstream c(ScriptsFolder(project) / L"Breaker.cpp", std::ios::binary);
        c << "#include \"Breaker.h\"\n"      // 1
             "#include <vector>\n"           // 2
             "static void Aim(int* p) {\n"   // 3
             "    *p = 1;\n"                 // 4
             "}\n"                           // 5
             "void Breaker::Tick(rm::Entity, float) {\n"  // 6
             "    if (how == 0) Aim(nullptr);\n"          // 7
             "    std::vector<int> v;\n"                  // 8
             "    v.at(static_cast<size_t>(how)) = 2;\n"  // 9
             "}\n";
    }
    ScriptBuildRequest req;
    req.project = project;
    req.engine = ExeFolder();
    req.sdk = {Repo() / L"plugins/rm_engine/game_production/runtime/sdk"};
    req.debuggable = true;
#ifdef _DEBUG
    req.debug = true;
#endif
    const ScriptBuildResult built = BuildScripts(req);
    for (const std::string& e : built.errors) std::printf("    %s\n", e.c_str());
    CHECK(built.ok && built.debuggable);
    if (!built.ok) return;
    CHECK(IsDebuggableDll(built.dll));
    {
        ScriptWorld world;
        std::string told;
        world.log = [&](int, std::string_view text) { told += std::string(text) + "\n"; };
        const RmApi api = MakeScriptApi(world);
        ScriptModule module;
        std::string why;
        CHECK(module.Load(built.dll, api, &why));
        const ScriptType* breaker = module.Find("Breaker");
        CHECK(breaker != nullptr);
        if (breaker) {
            Scene scene;
            scene.SetComponentTypes({&breaker->desc}, {&breaker->desc});
            scene.AddComponent(scene.Create("A"), breaker->desc);
            const int b = scene.Create("B");
            scene.AddComponent(b, breaker->desc);
            reflect::Load(breaker->desc, scene.Find(b)->FindComponent("Breaker")->value.Get(), json::Parse("{\"how\": 3}").value(), nullptr, nullptr);
            ScriptRunner runner;
            runner.Frame(scene, world, module, {}, 0.1f);
            CHECK(runner.Crashed() == 2);
            std::printf("    %s", told.c_str());
            CHECK(told.find("null") != std::string::npos);
            CHECK(told.find("Breaker.cpp(4) Aim ← Breaker.cpp(7) Breaker::Tick") != std::string::npos);
            CHECK(told.find("C++ の例外が投げられました: invalid vector subscript") != std::string::npos);
            CHECK(told.find("Breaker.cpp(9) Breaker::Tick") != std::string::npos);
            runner.Stop(scene, world, module, {});
        }
    }
    // 書き出し用のデバッグ情報: Scripts.pdb ができ、DLL にこの PC のパスは入らない。
    {
        ScriptBuildRequest e = req;
        e.forExport = true;
        const ScriptBuildResult exported = BuildScripts(e);
        CHECK(exported.ok && exported.pdb.filename() == L"Scripts.pdb");
        const std::string dll = ReadText(exported.dll);
        CHECK(dll.find("Scripts.pdb") != std::string::npos);
        CHECK(dll.find(PathToUtf8(project)) == std::string::npos);
        // (デバッグ用を切ると PDB は作らない)
        e.debuggable = false;
        const ScriptBuildResult plain = BuildScripts(e);
        CHECK(plain.ok && plain.pdb.empty() && !fs::exists(ScriptDllFolder(project, e.debug) / L"Export" / L"Scripts.pdb", ec));
    }
    fs::remove_all(project, ec);
}
