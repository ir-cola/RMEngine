#include "rm_engine/game_production/editor/ScriptBuild.h"

#include "base/Utf.h"
#include "platform/Process.h"
#include "platform/Win.h"
#include "rm_engine/game_production/runtime/Scripts.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <cwctype>
#include <system_error>

namespace rm::game_production {

namespace fs = std::filesystem;

namespace {

std::string Xml(std::string s) {
    std::string o;
    for (const char c : s) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            default: o += c;
        }
    }
    return o;
}

// MSBuild 用のフォルダ: 絶対パスで、最後にバックスラッシュをつける。
std::string Dir(const fs::path& p) {
    std::string s = PathToUtf8(fs::absolute(p).lexically_normal());
    if (!s.empty() && s.back() != '\\') s += '\\';
    return s;
}

bool IsScriptFile(const fs::path& p) {
    // 大文字の拡張子 (Foo.CPP) も MSBuild はビルドする: 見張りも同じに数える (2026-12-04)。
    std::wstring e = p.extension().native();
    for (wchar_t& ch : e) ch = static_cast<wchar_t>(std::towlower(ch));
    return e == L".h" || e == L".cpp" || e == L".hpp" || e == L".inl";
}

bool WriteIfChanged(const fs::path& p, const std::string& text, std::string* why) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    {
        std::ifstream in(p, std::ios::binary);
        if (in) {
            std::stringstream old;
            old << in.rdbuf();
            if (old.str() == text) return true;
        }
    }
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << text;
    if (!out) {
        if (why) *why = std::format("「{}」を書けませんでした", PathToUtf8(p));
        return false;
    }
    return true;
}

// コマンドラインを実行して待つ (platform::RunProcess: 自分のパイプだけを渡す)。終了コードを返す。
// 起動できなかったときは -1。
int Run(const std::wstring& commandLine, const fs::path& folder, std::string* output) {
    std::string error;
    // MSBuild のワーカーノードは、後のビルドのために残さない (残すとプロジェクトのフォルダを開いた
    // ままになり、消せなくなる) - コマンドラインに -nodeReuse:false をつけ、残ったものは RunProcess の
    // ジョブが終わらせる。
    static const std::map<std::wstring, std::wstring> env = [] {
        auto e = platform::CurrentEnvironment();
        e[L"MSBUILDDISABLENODEREUSE"] = L"1";
        // PDB の係 (リンクが使う) もこのエディターだけの物に: RunProcess は終わりに自分の起こした物を
        // 止めるので、ほかのビルドと分け合っていると、そちらが途中で失敗する。
        e[L"_MSPDBSRV_ENDPOINT_"] = L"rm_engine_" + std::to_wstring(GetCurrentProcessId());
        return e;
    }();
    const platform::ProcessResult r = platform::RunProcess(commandLine, folder, env, &error);
    if (!r.started) return -1;
    if (output) *output = r.output;
    return static_cast<int>(r.exitCode);
}

// ビルドは、この PC のどのプロセスでも、1 プロジェクトにつき一度に 1 つだけ (ビルド中に閉じた
// エディターは MSBuild を動かしたままにする。開き直すと 2 つ目のビルドが同じ番号と同じ Obj
// フォルダを使ってしまう)。名前つきミューテックス: ビルドが終わるか、そのプロセスが終わると解放される。
class ProjectLock {
public:
    explicit ProjectLock(const fs::path& project) {
        std::wstring key = fs::absolute(project).lexically_normal().native();
        for (wchar_t& c : key) c = static_cast<wchar_t>(towlower(c));
        const size_t hash = std::hash<std::wstring>{}(key);
        mutex_ = CreateMutexW(nullptr, FALSE, (L"Local\\RmEngineScriptBuild_" + std::to_wstring(hash)).c_str());
        if (!mutex_) return;
        const DWORD w = WaitForSingleObject(mutex_, 10 * 60 * 1000);  // このプロジェクトのビルドがどこかでまだ動いている: 待つ
        held_ = w == WAIT_OBJECT_0 || w == WAIT_ABANDONED;
    }
    ~ProjectLock() {
        if (held_) ReleaseMutex(mutex_);
        if (mutex_) CloseHandle(mutex_);
    }
    bool Held() const { return held_; }

private:
    HANDLE mutex_ = nullptr;
    bool held_ = false;
};

std::wstring Quote(const fs::path& p) { return L"\"" + p.native() + L"\""; }

std::string ReadText(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    std::string t = s.str();
    if (t.size() >= 3 && static_cast<unsigned char>(t[0]) == 0xEF && static_cast<unsigned char>(t[1]) == 0xBB &&
        static_cast<unsigned char>(t[2]) == 0xBF) {
        t.erase(0, 3);  // MSBuild のファイルロガーが書く UTF-8 の印 (BOM)
    }
    return t;
}

}  // namespace

fs::path ScriptsFolder(const fs::path& project) { return project / L"Assets" / L"Scripts"; }
fs::path ScriptBuildFolder(const fs::path& project) { return project / L"Library" / L"Scripts"; }
fs::path ScriptSolution(const fs::path& project) { return project / L"Scripts.sln"; }
fs::path ScriptDllFolder(const fs::path& project, bool debug) {
    return debug ? ScriptBuildFolder(project) / L"Debug" : ScriptBuildFolder(project);
}

long long ScriptSourcesTime(const fs::path& project) {
    long long newest = 0, count = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(ScriptsFolder(project), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2) || !IsScriptFile(it->path())) continue;
        ++count;
        newest = std::max<long long>(newest, it->last_write_time(e2).time_since_epoch().count());
    }
    return count == 0 ? 0 : newest + count;  // (ファイルを消したときも変わる)
}

std::string ScriptHeadersFingerprint(const fs::path& project) {
    std::vector<std::pair<std::string, fs::path>> headers;  // (場所の文字, ファイル): 場所の順に並べて、見る順を決める
    const fs::path root = ScriptsFolder(project);
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2) || !IsScriptFile(it->path())) continue;
        std::wstring ext = it->path().extension().native();
        for (wchar_t& ch : ext) ch = static_cast<wchar_t>(std::towlower(ch));
        if (ext == L".cpp") continue;
        headers.emplace_back(WideToUtf8(it->path().lexically_relative(root).generic_wstring()), it->path());
    }
    if (headers.empty()) return {};
    std::sort(headers.begin(), headers.end());
    uint64_t h = 14695981039346656037ull;  // FNV-1a (64 ビット)
    auto mix = [&h](std::string_view bytes) {
        for (const char c : bytes) {
            h ^= static_cast<unsigned char>(c);
            h *= 1099511628211ull;
        }
        h ^= 0xFF;  // (区切り: "ab" + "c" と "a" + "bc" を分ける)
        h *= 1099511628211ull;
    };
    for (const auto& [name, file] : headers) {
        mix(name);
        mix(ReadText(file));
    }
    return std::format("{:016x}", h);
}

void QuotedIncludes(std::string_view source, std::vector<std::string>& out) {
    size_t at = 0;
    while (at < source.size()) {
        size_t end = source.find('\n', at);
        if (end == std::string_view::npos) end = source.size();
        std::string_view line = source.substr(at, end - at);
        at = end + 1;
        size_t i = line.find_first_not_of(" \t");
        if (i == std::string_view::npos || line[i] != '#') continue;
        i = line.find_first_not_of(" \t", i + 1);
        if (i == std::string_view::npos || line.substr(i, 7) != "include") continue;
        const size_t open = line.find('"', i + 7);
        if (open == std::string_view::npos || line.find_first_not_of(" \t", i + 7) != open) continue;  // (<std> は見ない)
        const size_t close = line.find('"', open + 1);
        if (close == std::string_view::npos) continue;
        std::string_view name = line.substr(open + 1, close - open - 1);
        if (const size_t slash = name.find_last_of("/\\"); slash != std::string_view::npos) name.remove_prefix(slash + 1);
        if (!name.empty() && std::find(out.begin(), out.end(), name) == out.end()) out.emplace_back(name);
    }
}

std::vector<std::string> ScriptIncludes(const fs::path& project) {
    std::vector<std::string> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(ScriptsFolder(project), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2) || !IsScriptFile(it->path())) continue;
        std::ifstream in(it->path(), std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        QuotedIncludes(text, out);
    }
    return out;
}

bool IsInsideFolder(const fs::path& path, const fs::path& folder) {
    auto norm = [](const fs::path& p) {
        std::wstring s = p.lexically_normal().native();
        for (wchar_t& c : s) c = c == L'/' ? L'\\' : static_cast<wchar_t>(std::towlower(c));
        if (!s.empty() && s.back() != L'\\') s += L'\\';
        return s;
    };
    const std::wstring a = norm(path), b = norm(folder);
    return b.size() > 1 && a.size() >= b.size() && a.compare(0, b.size(), b) == 0;
}

std::string ScriptVcxproj(const ScriptBuildRequest& r) {
    std::string sdk;
    for (const fs::path& p : r.sdk) sdk += Xml(Dir(p)) + ";";
    const std::string engine = Xml(Dir(r.engine));
    std::string o;
    o += R"(<?xml version="1.0" encoding="utf-8"?>
<!-- RM Engine が作りました (プロジェクトを開くたびに書き直します)。スクリプトは Assets/Scripts に書きます。
     Written by RM Engine (again every time the project is opened). Write scripts in Assets/Scripts. -->
<Project DefaultTargets="Build" xmlns="http://schemas.microsoft.com/developer/msbuild/2003">
  <ItemGroup Label="ProjectConfigurations">
    <ProjectConfiguration Include="Debug|x64"><Configuration>Debug</Configuration><Platform>x64</Platform></ProjectConfiguration>
    <ProjectConfiguration Include="Release|x64"><Configuration>Release</Configuration><Platform>x64</Platform></ProjectConfiguration>
  </ItemGroup>
  <PropertyGroup Label="Globals">
    <VCProjectVersion>17.0</VCProjectVersion>
    <ProjectGuid>{6D2B1E3A-5C1F-4E7A-9B0D-2A4C8E7F1D35}</ProjectGuid>
    <RootNamespace>Scripts</RootNamespace>
    <WindowsTargetPlatformVersion>10.0</WindowsTargetPlatformVersion>
)";
    o += "    <RmEngineDir Condition=\"'$(RmEngineDir)' == ''\">" + engine + "</RmEngineDir>\n";
    o += "    <RmSdkDirs>" + sdk + "</RmSdkDirs>\n";
    o += R"(    <RmScriptsDir>$(MSBuildThisFileDirectory)..\..\Assets\Scripts\</RmScriptsDir>
  </PropertyGroup>
  <Import Project="$(VCTargetsPath)\Microsoft.Cpp.Default.props" />
  <PropertyGroup>
    <ConfigurationType>DynamicLibrary</ConfigurationType>
    <PlatformToolset>v143</PlatformToolset>
    <CharacterSet>Unicode</CharacterSet>
    <UseDebugLibraries Condition="'$(Configuration)' == 'Debug'">true</UseDebugLibraries>
    <UseDebugLibraries Condition="'$(Configuration)' == 'Release'">false</UseDebugLibraries>
    <WholeProgramOptimization>false</WholeProgramOptimization>
  </PropertyGroup>
  <Import Project="$(VCTargetsPath)\Microsoft.Cpp.props" />
  <PropertyGroup>
    <OutDir Condition="'$(OutDir)' == '' Or '$(OutDir)' == '$(SolutionDir)$(Platform)\$(Configuration)\'">$(MSBuildThisFileDirectory)Build\</OutDir>
    <IntDir>$(MSBuildThisFileDirectory)Obj\$(Configuration)\</IntDir>
    <IncludePath>$(RmScriptsDir);$(MSBuildThisFileDirectory)Globals\;$(RmSdkDirs);$(IncludePath)</IncludePath>
  </PropertyGroup>
)";
    // Visual Studio の F5: このプロジェクトを開いたエディターをデバッガーの下で始める。
    if (!r.projectFile.empty()) {
        o += "  <PropertyGroup>\n";
        o += "    <LocalDebuggerCommand>$(RmEngineDir)RM_Engine.exe</LocalDebuggerCommand>\n";
        o += "    <LocalDebuggerCommandArguments>--project \"$(MSBuildThisFileDirectory)..\\..\\" + Xml(PathToUtf8(r.projectFile.filename())) +
             "\"</LocalDebuggerCommandArguments>\n";
        o += "    <LocalDebuggerWorkingDirectory>$(RmEngineDir)</LocalDebuggerWorkingDirectory>\n";
        o += "    <LocalDebuggerDebuggerType>NativeOnly</LocalDebuggerDebuggerType>\n";
        o += "    <DebuggerFlavor>WindowsLocalDebugger</DebuggerFlavor>\n";
        o += "  </PropertyGroup>\n";
    }
    o += R"(  <ItemDefinitionGroup>
    <ClCompile>
      <LanguageStandard>stdcpp20</LanguageStandard>
      <!-- デバッグ情報は .obj に (/Z7)。コンパイル中に PDB の係 (mspdbsrv) を使うと、同じ PC で同時に
           動くほかのビルドと取り合って失敗することがある。PDB はリンクで 1 つにまとまる。 -->
      <DebugInformationFormat>OldStyle</DebugInformationFormat>
      <AdditionalOptions>/utf-8 /Zc:__cplusplus %(AdditionalOptions)</AdditionalOptions>
      <WarningLevel>Level3</WarningLevel>
      <MultiProcessorCompilation>true</MultiProcessorCompilation>
      <PreprocessorDefinitions>NOMINMAX;WIN32_LEAN_AND_MEAN;%(PreprocessorDefinitions)</PreprocessorDefinitions>
      <RuntimeLibrary Condition="'$(Configuration)' == 'Debug'">MultiThreadedDebugDLL</RuntimeLibrary>
      <RuntimeLibrary Condition="'$(Configuration)' == 'Release'">MultiThreadedDLL</RuntimeLibrary>
      <Optimization Condition="'$(Configuration)' == 'Release'">MaxSpeed</Optimization>
    </ClCompile>
    <!-- デバッガー用 (RmNoOptimize): 行と変数がそのまま見えるように。C ランタイムは変えない。 -->
    <ClCompile Condition="'$(RmNoOptimize)' == 'true'">
      <Optimization>Disabled</Optimization>
      <InlineFunctionExpansion>Disabled</InlineFunctionExpansion>
      <SupportJustMyCode>true</SupportJustMyCode>
    </ClCompile>
    <ClCompile Condition="'$(RmForExport)' == 'true' And '$(RmNoOptimize)' != 'true'">
      <DebugInformationFormat>None</DebugInformationFormat>
    </ClCompile>
    <Link>
      <GenerateDebugInformation Condition="'$(RmForExport)' != 'true' Or '$(RmNoOptimize)' == 'true'">true</GenerateDebugInformation>
      <GenerateDebugInformation Condition="'$(RmForExport)' == 'true' And '$(RmNoOptimize)' != 'true'">false</GenerateDebugInformation>
      <!-- 書き出したゲーム: DLL には PDB の名前だけ (この PC のパスを入れない) -->
      <AdditionalOptions Condition="'$(RmForExport)' == 'true' And '$(RmNoOptimize)' == 'true'">/PDBALTPATH:%25_PDB%25 %(AdditionalOptions)</AdditionalOptions>
    </Link>
  </ItemDefinitionGroup>
  <ItemGroup>
    <ClCompile Include="$(RmScriptsDir)**\*.cpp" />
    <ClCompile Include="$(MSBuildThisFileDirectory)Generated\rm_scripts.cpp" />
    <ClInclude Include="$(RmScriptsDir)**\*.h" />
    <ClInclude Include="$(MSBuildThisFileDirectory)Globals\RmGlobals.h" />
  </ItemGroup>
  <!-- rmgen reads the scripts' headers (RM_SCRIPT / RM_PROPERTY) and writes their registration. -->
  <Target Name="RmGenScripts" BeforeTargets="ClCompile">
    <Exec Command="&quot;$(RmEngineDir)rmgen.exe&quot; --scripts --out &quot;$(MSBuildThisFileDirectory)Generated&quot; --root &quot;$(RmScriptsDir).&quot;" StdOutEncoding="UTF-8" />
  </Target>
  <Import Project="$(VCTargetsPath)\Microsoft.Cpp.targets" />
</Project>
)";
    return o;
}

std::string ScriptSln() {
    return "\xEF\xBB\xBF\r\n"
           "Microsoft Visual Studio Solution File, Format Version 12.00\r\n"
           "# Visual Studio Version 17\r\n"
           "VisualStudioVersion = 17.0.31903.59\r\n"
           "MinimumVisualStudioVersion = 10.0.40219.1\r\n"
           "Project(\"{8BC9CEB8-8B4A-11D0-8D11-00A0C91BC942}\") = \"Scripts\", \"Library\\Scripts\\Scripts.vcxproj\", "
           "\"{6D2B1E3A-5C1F-4E7A-9B0D-2A4C8E7F1D35}\"\r\n"
           "EndProject\r\n"
           "Global\r\n"
           "\tGlobalSection(SolutionConfigurationPlatforms) = preSolution\r\n"
           "\t\tDebug|x64 = Debug|x64\r\n"
           "\t\tRelease|x64 = Release|x64\r\n"
           "\tEndGlobalSection\r\n"
           "\tGlobalSection(ProjectConfigurationPlatforms) = postSolution\r\n"
           "\t\t{6D2B1E3A-5C1F-4E7A-9B0D-2A4C8E7F1D35}.Debug|x64.ActiveCfg = Debug|x64\r\n"
           "\t\t{6D2B1E3A-5C1F-4E7A-9B0D-2A4C8E7F1D35}.Debug|x64.Build.0 = Debug|x64\r\n"
           "\t\t{6D2B1E3A-5C1F-4E7A-9B0D-2A4C8E7F1D35}.Release|x64.ActiveCfg = Release|x64\r\n"
           "\t\t{6D2B1E3A-5C1F-4E7A-9B0D-2A4C8E7F1D35}.Release|x64.Build.0 = Release|x64\r\n"
           "\tEndGlobalSection\r\n"
           "EndGlobal\r\n";
}

bool IsDebuggableDll(const fs::path& dll) {
    if (dll.empty()) return false;
    fs::path mark = dll;
    mark.replace_extension(L".noopt");
    std::error_code ec;
    return fs::exists(mark, ec);
}

fs::path GlobalsHeaderFile(const fs::path& project) { return ScriptBuildFolder(project) / L"Globals" / L"RmGlobals.h"; }

std::string GlobalsHeader(const std::vector<GlobalVariable>& globals, std::vector<std::string>* skipped) {
    std::string o;
    o += "// RmGlobals.h - RM Engine が書きます (ゲームの設定の「グローバル変数」から。書き換えても次のビルドで戻ります)。\n";
    o += "// Written by RM Engine from the game settings' global variables (do not edit: written again).\n";
    o += "// RM.h includes it: a script writes Global::score.\n";
    o += "#pragma once\n\n";
    o += "namespace Global {\n";
    std::vector<std::string> seen;
    for (const GlobalVariable& g : globals) {
        if (!IsGlobalName(g.name) || std::find(seen.begin(), seen.end(), g.name) != seen.end()) {
            if (skipped && !g.name.empty()) skipped->push_back(g.name);
            continue;
        }
        seen.push_back(g.name);
        const char* type = g.type == GlobalType::Bool     ? "bool"
                           : g.type == GlobalType::Int    ? "int"
                           : g.type == GlobalType::Float  ? "float"
                           : g.type == GlobalType::String ? "std::string"
                           : g.type == GlobalType::Vec2   ? "::rm::Vec2"
                                                          : "::rm::Vec3";
        // (名前と型だけ: 初めの値 は Play で読む - 1 つ変えてもビルドし直しにはならない)
        o += std::format("inline constexpr ::rm::GlobalVar<{}> {}{{\"{}\"}};\n", type, g.name, g.name);
    }
    o += "}  // namespace Global\n";
    return o;
}

bool WriteScriptProject(const ScriptBuildRequest& r, std::string* why) {
    std::error_code ec;
    fs::create_directories(ScriptsFolder(r.project), ec);
    fs::create_directories(GlobalsHeaderFile(r.project).parent_path(), ec);
    return WriteIfChanged(ScriptBuildFolder(r.project) / L"Scripts.vcxproj", ScriptVcxproj(r), why) &&
           WriteIfChanged(ScriptSolution(r.project), ScriptSln(), why) && WriteIfChanged(GlobalsHeaderFile(r.project), GlobalsHeader(r.globals), why);
}

fs::path FindMSBuild() {
    wchar_t pf[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"ProgramFiles(x86)", pf, MAX_PATH)) return {};
    const fs::path vswhere = fs::path(pf) / L"Microsoft Visual Studio" / L"Installer" / L"vswhere.exe";
    std::error_code ec;
    if (!fs::exists(vswhere, ec)) return {};
    std::string out;
    const std::wstring cmd = Quote(vswhere) +
                             L" -latest -products * -requires Microsoft.Component.MSBuild -find MSBuild\\**\\Bin\\MSBuild.exe -utf8 -nologo";
    if (Run(cmd, {}, &out) != 0) return {};
    const std::string first = out.substr(0, out.find_first_of("\r\n"));
    if (first.empty()) return {};
    const fs::path p = PathFromUtf8(first);
    return fs::exists(p, ec) ? p : fs::path();
}

std::vector<std::string> ErrorLines(const std::string& output) {
    std::vector<std::string> lines;
    std::istringstream in(output);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.find(": error ") == std::string::npos && line.find(": fatal error ") == std::string::npos) continue;
        // MSBuild は行の終わりに " [プロジェクト]" をつける: ここでは要らない。
        if (const size_t b = line.rfind(" ["); b != std::string::npos && line.back() == ']') line.erase(b);
        while (!line.empty() && line.front() == ' ') line.erase(0, 1);
        if (std::find(lines.begin(), lines.end(), line) == lines.end()) lines.push_back(line);
    }
    return lines;
}

ScriptBuildResult BuildScripts(const ScriptBuildRequest& r) {
    ScriptBuildResult res;
    if (ScriptSourcesTime(r.project) == 0) {
        res.nothingToBuild = true;
        res.summary = "スクリプトはありません (Assets/Scripts に .h / .cpp がありません)";
        return res;
    }
    const fs::path msbuild = FindMSBuild();
    if (msbuild.empty()) {
        res.noVisualStudio = true;
        res.summary = "Visual Studio 2022 (「C++ によるデスクトップ開発」) が見つからないので、スクリプトをビルドできません";
        return res;
    }
    const ProjectLock lock(r.project);
    if (!lock.Held()) {
        res.summary = "ほかのスクリプトのビルドが終わらないので、ビルドしませんでした (もう一度ためしてください)";
        return res;
    }
    std::string why;
    if (!WriteScriptProject(r, &why)) {
        res.summary = why;
        return res;
    }
    // Release と Debug は別々にする (もう一方の DLL は読み込まない: RmModuleFlag_Debug)。書き出しは
    // エンジンと同じ作りでビルドする: そのゲームは、このエンジンの隣にあるゲームキットから、同じ
    // やり方でビルドして作る (Debug のエンジンのゲームは Debug のもの - Release の Scripts.dll は
    // それには読み込まれない)。
    const fs::path folder = ScriptDllFolder(r.project, r.debug);
    std::error_code mk;
    fs::create_directories(folder, mk);
    // 毎回新しい名前にする (Scripts_0007.dll): エディターが読み込んだものには上書きできない。
    // 書き出しのときは、いつも Export/ の Scripts.dll で、別にビルドする (自分のオブジェクトで)。
    const int number = r.forExport ? 0 : std::max(0, ScriptDllNumber(LatestScriptDll(folder).filename().native())) + 1;
    const std::wstring name = r.forExport ? std::wstring(L"Scripts") : Utf8ToWide(std::format("Scripts_{:04}", number));
    const fs::path outFolder = r.forExport ? folder / L"Export" : folder;
    const fs::path log = folder / (r.forExport ? L"build_export.log" : L"build.log");
    // (フォルダはバックスラッシュで終わり、それが閉じの引用符をエスケープしてしまう: 引用符の中では 2 つにする。)
    auto folderArg = [](const char* key, const fs::path& p) { return L" \"" + Utf8ToWide(key) + Utf8ToWide(Dir(p)) + L"\\\""; };
    std::wstring cmd = Quote(msbuild) + L" " + Quote(ScriptBuildFolder(r.project) / L"Scripts.vcxproj") + L" -nologo -v:quiet -m -nodeReuse:false -p:Configuration=" +
                       (r.debug ? L"Debug" : L"Release") + L" -p:Platform=x64 -p:TargetName=" + name + folderArg("-p:OutDir=", outFolder) +
                       folderArg("-p:RmEngineDir=", r.engine) + L" \"-flp:LogFile=" + log.native() + L";Encoding=UTF-8;Verbosity=minimal\"";
    if (r.rebuild && !r.forExport) cmd += L" -t:Rebuild";  // (すべてのオブジェクトをもう一度)
    // MSBuild は Windows の一時フォルダー (%TEMP%) の中のヘッダーを、ビルドの元として記録しない
    // (MSB8029 の警告。ファイルの見張りが一時フォルダーを除く)。そこにあるプロジェクトでは、ヘッダーを
    // 変えても、それを読む .cpp と登録 (rm_scripts.cpp: フックがあるかをヘッダーから決める) が作り直されず、
    // 足した OnEvent・EndPlay が呼ばれなかった (2026-12-07)。ヘッダーが前のビルドから変わっていたら、
    // オブジェクトを消して全部作り直す (ほかの場所では MSBuild が変わった物だけを作り直す)。
    const fs::path intDir = r.forExport ? folder / L"ObjExport" : ScriptBuildFolder(r.project) / L"Obj" / (r.debug ? L"Debug" : L"Release");
    const fs::path headerStamp = intDir / L"rm_headers.sum";
    const std::string headers = ScriptHeadersFingerprint(r.project);
    {
        std::error_code te;
        const fs::path temp = fs::weakly_canonical(fs::temp_directory_path(te), te);
        std::error_code pe;
        const fs::path here = fs::weakly_canonical(fs::absolute(r.project, pe), pe);
        if (!temp.empty() && IsInsideFolder(here, temp) && ReadText(headerStamp) != headers) {
            for (fs::directory_iterator it(intDir, te), end; !te && it != end; it.increment(te)) {
                std::wstring ext = it->path().extension().native();
                for (wchar_t& ch : ext) ch = static_cast<wchar_t>(std::towlower(ch));
                std::error_code e2;
                if (ext == L".obj") fs::remove(it->path(), e2);
            }
        }
    }
    if (r.debuggable) cmd += L" -p:RmNoOptimize=true";
    if (r.forExport) {
        std::error_code e0;
        fs::remove(outFolder / L"Scripts.dll", e0);  // (これが失敗しても、前の書き出しのものは消さない)
        fs::remove(outFolder / L"Scripts.pdb", e0);
        cmd += L" -p:RmForExport=true" + folderArg("-p:IntDir=", folder / L"ObjExport");
    }
    // 前のビルドのログを先に消す: MSBuild を始められなかったときに、古いエラーを今回のものとして
    // 出さない (2026-12-04)。
    std::error_code old;
    fs::remove(log, old);
    const int code = Run(cmd, folder, nullptr);
    const std::string text = ReadText(log);
    res.errors = ErrorLines(text);
    const fs::path dll = outFolder / (name + L".dll");
    std::error_code ec;
    if (code != 0 || !fs::exists(dll, ec)) {
        res.summary = std::format("スクリプトのビルドに失敗しました (エラー {} 個)。前のスクリプトのまま動きます", res.errors.size());
        if (res.errors.empty() && code == -1) res.errors.push_back("MSBuild を始められませんでした");
        return res;
    }
    WriteIfChanged(headerStamp, headers, nullptr);  // (このヘッダーで作り終えた)
    res.ok = true;
    res.dll = dll;
    res.debuggable = r.debuggable;
    res.summary = std::format("スクリプトをビルドしました ({}{})", WideToUtf8(name + L".dll"), r.debuggable ? "、デバッグ用: 最適化なし" : "");
    if (r.forExport) {
        if (r.debuggable && fs::exists(outFolder / L"Scripts.pdb", ec)) res.pdb = outFolder / L"Scripts.pdb";
        return res;
    }
    {
        // 次にプロジェクトを開いた時のために、最適化なしで作ったという印を残す。
        const fs::path mark = folder / (name + L".noopt");
        if (r.debuggable) {
            std::ofstream(mark, std::ios::binary) << "1";
        } else {
            fs::remove(mark, ec);
        }
    }
    // 古い DLL (2 つ前とそれ以前) は要らない: 消せるときに消す (使用中のものは残る)。
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path p = it->path();
        const fs::path stem = p.stem();
        const int n = ScriptDllNumber(stem.native() + L".dll");
        const std::wstring ext = p.extension().native();
        if (n >= 0 && n < number - 1 &&
            (ext == L".dll" || ext == L".pdb" || ext == L".exp" || ext == L".lib" || ext == L".ilk" || ext == L".noopt")) {
            std::error_code e2;
            fs::remove(p, e2);
        }
    }
    return res;
}

}  // namespace rm::game_production
